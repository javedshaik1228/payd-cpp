// Milestone 4: hashing, rate limiting, idempotency and the HTTP API.
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <chrono>

#include "fakes.hpp"
#include "payd/api.hpp"
#include "payd/sha256.hpp"

using namespace payd;
using namespace std::chrono_literals;
using nlohmann::json;
using payd::test::FakeAcquirer;
using payd::test::FixedRisk;
using payd::test::RecordingSink;

// ---- SHA-256 and HMAC: the standard test vectors ----------------------------

TEST(Sha256, KnownVectors) {
  EXPECT_EQ(to_hex(sha256("")), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  EXPECT_EQ(to_hex(sha256("abc")), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  EXPECT_EQ(to_hex(sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")),
            "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  EXPECT_EQ(to_hex(sha256(std::string(1000000, 'a'))),
            "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

TEST(Hmac, Rfc4231Vectors) {
  // Test case 2.
  EXPECT_EQ(to_hex(hmac_sha256("Jefe", "what do ya want for nothing?")),
            "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
  // Test case 6: a key longer than the block is hashed first.
  EXPECT_EQ(to_hex(hmac_sha256(std::string(131, '\xaa'), "Test Using Larger Than Block-Size Key - Hash Key First")),
            "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
}

TEST(ConstantTimeEqual, ComparesContents) {
  EXPECT_TRUE(constant_time_equal("abc", "abc"));
  EXPECT_FALSE(constant_time_equal("abc", "abd"));
  EXPECT_FALSE(constant_time_equal("abc", "ab"));
}

// ---- The rate limiter, on a clock the test moves -------------------------------

namespace {
struct FakeClock {
  std::chrono::steady_clock::time_point now{};
  RateLimiter::Clock fn() {
    return [this] { return now; };
  }
};
}  // namespace

TEST(RateLimiter, BurstThenRefill) {
  FakeClock clock;
  RateLimiter l(2, 5, clock.fn());  // 2 per second, burst 5
  for (int i = 0; i < 5; ++i) EXPECT_TRUE(l.allow("m42").allowed) << "request " << i + 1 << " of the burst";
  auto d = l.allow("m42");
  EXPECT_FALSE(d.allowed);
  EXPECT_EQ(d.retry_after, 500ms) << "one token every 500ms";
  clock.now += d.retry_after;
  EXPECT_TRUE(l.allow("m42").allowed);
  EXPECT_FALSE(l.allow("m42").allowed);
  EXPECT_TRUE(l.allow("m7").allowed) << "keys are independent";
  clock.now += 1h;
  int allowed = 0;
  for (int i = 0; i < 10; ++i) allowed += l.allow("m42").allowed ? 1 : 0;
  EXPECT_EQ(allowed, 5) << "refill is capped at the burst";
}

TEST(RateLimiter, SustainedRateIsExact) {
  FakeClock clock;
  RateLimiter l(10, 1, clock.fn());
  int allowed = 0;
  for (int i = 0; i < 1000; ++i) {  // 10 seconds in 10ms steps
    allowed += l.allow("k").allowed ? 1 : 0;
    clock.now += 10ms;
  }
  EXPECT_EQ(allowed, 100) << "integer nanoseconds don't drift";
}

// ---- The API ---------------------------------------------------------------------

namespace {

struct ApiTest : ::testing::Test {
  Ledger ledger;
  MerchantDirectory merchants;
  FakeAcquirer bank;
  FixedRisk risk;
  RecordingSink sink;
  PaymentService svc{ledger, merchants, bank, risk, sink};
  FakeClock clock;
  RateLimiter limiter{100, 100, clock.fn()};
  IdempotencyStore idem;
  Api api{svc, merchants, ledger, limiter, idem};

  void SetUp() override {
    ASSERT_TRUE(merchants.add({"m42", "Shop", Api::hash_api_key("sk_test_m42"), "", "", 290}));
    ASSERT_TRUE(merchants.add({"m7", "Other", Api::hash_api_key("sk_test_m7"), "", "", 0}));
  }

  HttpResponse call(std::string method, std::string path, std::string payload = "", std::string key = "sk_test_m42",
                    std::string idem_key = "") {
    HttpRequest r;
    r.method = std::move(method);
    auto q = path.find('?');
    if (q != std::string::npos) {
      auto query = path.substr(q + 1);
      auto eq = query.find('=');
      r.query[query.substr(0, eq)] = query.substr(eq + 1);
      path.resize(q);
    }
    r.path = std::move(path);
    r.body = std::move(payload);
    if (!key.empty()) r.headers["authorization"] = "Bearer " + key;
    if (!idem_key.empty()) r.headers["idempotency-key"] = idem_key;
    return api.handle(r);
  }
  static json body(const HttpResponse& r) { return json::parse(r.body); }
};

}  // namespace

TEST_F(ApiTest, HealthNeedsNoKey) {
  auto r = call("GET", "/healthz", "", "");
  EXPECT_EQ(r.status, 200);
  EXPECT_EQ(r.body, "ok\n");
}

TEST_F(ApiTest, RequestsNeedAValidKey) {
  auto none = call("GET", "/v1/payments/x", "", "");
  EXPECT_EQ(none.status, 401);
  EXPECT_EQ(none.headers["content-type"], "application/problem+json");
  EXPECT_EQ(call("GET", "/v1/payments/x", "", "sk_wrong").status, 401);
  EXPECT_FALSE(none.headers["x-request-id"].empty()) << "every response carries a request ID";
}

TEST_F(ApiTest, CreateGetCaptureRefund) {
  auto created = call("POST", "/v1/payments", R"({"amount":"100.00","currency":"USD"})");
  ASSERT_EQ(created.status, 201) << created.body;
  auto p = body(created);
  EXPECT_EQ(p["status"], "authorized");
  EXPECT_EQ(p["amount"], "100.00");
  const std::string id = p["id"];

  EXPECT_EQ(body(call("GET", "/v1/payments/" + id))["status"], "authorized");
  auto cap = call("POST", "/v1/payments/" + id + "/capture");
  ASSERT_EQ(cap.status, 200) << cap.body;
  EXPECT_EQ(body(cap)["status"], "captured");

  auto bal = body(call("GET", "/v1/balance?currency=USD"));
  EXPECT_EQ(bal["available"], "97.10");

  auto ref = call("POST", "/v1/payments/" + id + "/refunds", R"({"amount":"10.00"})");
  ASSERT_EQ(ref.status, 200) << ref.body;
  EXPECT_EQ(body(ref)["refunded"], "10.00");
}

TEST_F(ApiTest, ErrorsAreProblemDetailsWithTheRightStatus) {
  EXPECT_EQ(call("POST", "/v1/payments", "not json").status, 400);
  EXPECT_EQ(call("POST", "/v1/payments", R"({"amount":"1.00"})").status, 400);
  EXPECT_EQ(call("POST", "/v1/payments", R"({"amount":"1.00","currency":"USD","extra":"x"})").status, 400)
      << "unknown fields are refused";
  EXPECT_EQ(call("POST", "/v1/payments", R"({"amount":"1.001","currency":"USD"})").status, 422);
  EXPECT_EQ(call("POST", "/v1/payments", R"({"amount":"1.00","currency":"XYZ"})").status, 422);
  EXPECT_EQ(call("GET", "/v1/payments/pay_404").status, 404);
  EXPECT_EQ(call("GET", "/v1/nothing").status, 404);
  auto created = body(call("POST", "/v1/payments", R"({"amount":"1.00","currency":"USD"})"));
  const std::string id = created["id"];
  auto twice = call("POST", "/v1/payments/" + id + "/refunds", R"({"amount":"1.00"})");
  EXPECT_EQ(twice.status, 409) << "refunding an uncaptured payment";
  EXPECT_EQ(body(twice)["type"], "https://payd.example/problems/invalid_state");
  bank.unavailable = true;
  EXPECT_EQ(call("POST", "/v1/payments/" + id + "/capture").status, 503);
}

TEST_F(ApiTest, AnotherMerchantsPaymentIsNotFound) {
  const std::string id = body(call("POST", "/v1/payments", R"({"amount":"1.00","currency":"USD"})"))["id"];
  EXPECT_EQ(call("GET", "/v1/payments/" + id, "", "sk_test_m7").status, 404);
}

TEST_F(ApiTest, IdempotencyKeyReplaysTheFirstResponse) {
  const auto req = R"({"amount":"5.00","currency":"USD"})";
  auto first = call("POST", "/v1/payments", req, "sk_test_m42", "order-1");
  auto again = call("POST", "/v1/payments", req, "sk_test_m42", "order-1");
  ASSERT_EQ(first.status, 201);
  EXPECT_EQ(again.status, 201);
  EXPECT_EQ(again.body, first.body);
  EXPECT_EQ(again.headers["idempotent-replayed"], "true");
  EXPECT_EQ(bank.authorizations, 1);
  auto different = call("POST", "/v1/payments", R"({"amount":"6.00","currency":"USD"})", "sk_test_m42", "order-1");
  EXPECT_EQ(different.status, 422);
  auto other = call("POST", "/v1/payments", req, "sk_test_m7", "order-1");
  EXPECT_EQ(other.status, 201);
  EXPECT_NE(body(other)["id"], body(first)["id"]) << "keys are scoped per merchant";
}

TEST_F(ApiTest, ServerErrorsAreNotStoredForReplay) {
  const std::string id = body(call("POST", "/v1/payments", R"({"amount":"1.00","currency":"USD"})"))["id"];
  bank.unavailable = true;
  EXPECT_EQ(call("POST", "/v1/payments/" + id + "/capture", "", "sk_test_m42", "cap-1").status, 503);
  bank.unavailable = false;
  EXPECT_EQ(call("POST", "/v1/payments/" + id + "/capture", "", "sk_test_m42", "cap-1").status, 200)
      << "a retry after a 503 does the work";
}

TEST_F(ApiTest, RateLimitAnswers429WithRetryAfter) {
  RateLimiter tight(1, 2, clock.fn());
  Api limited{svc, merchants, ledger, tight, idem};
  HttpRequest r{"GET", "/v1/balance", {{"currency", "USD"}}, {{"authorization", "Bearer sk_test_m42"}}, ""};
  EXPECT_EQ(limited.handle(r).status, 200);
  EXPECT_EQ(limited.handle(r).status, 200);
  auto refused = limited.handle(r);
  EXPECT_EQ(refused.status, 429);
  EXPECT_EQ(refused.headers["retry-after"], "1");
}

TEST_F(ApiTest, BalanceForANewMerchantIsZero) {
  auto r = call("GET", "/v1/balance?currency=USD", "", "sk_test_m7");
  ASSERT_EQ(r.status, 200);
  EXPECT_EQ(body(r)["available"], "0.00");
}
