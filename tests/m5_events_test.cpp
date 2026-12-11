// Milestone 5: the outbox, webhook signatures and the dispatcher.
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <chrono>

#include "fakes.hpp"
#include "payd/api.hpp"
#include "payd/webhook.hpp"

using namespace payd;
using namespace std::chrono_literals;
using payd::test::FakeAcquirer;
using payd::test::FixedRisk;

namespace {

Currency usd() { return Currency::from_code("USD").value(); }

// FakePoster answers with a scripted list of statuses (then 200s) and
// records what it was sent.
class FakePoster : public HttpPoster {
 public:
  Result<int> post(const std::string& url, const std::string& body,
                   const std::map<std::string, std::string>& headers) override {
    calls.push_back({url, body, headers});
    if (!script.empty()) {
      const int s = script.front();
      script.erase(script.begin());
      if (s < 0) return fail(Errc::unavailable, "connection refused");
      return s;
    }
    return 200;
  }
  struct Call {
    std::string url, body;
    std::map<std::string, std::string> headers;
  };
  std::vector<int> script;  // -1 means no response at all
  std::vector<Call> calls;
};

SysTime at(std::int64_t unix_seconds) { return SysTime(std::chrono::seconds(unix_seconds)); }

}  // namespace

TEST(Signature, SignAndVerify) {
  const auto h = sign("whsec_test", 1700000000, R"({"a":1})");
  EXPECT_TRUE(h.starts_with("t=1700000000,v1="));
  EXPECT_TRUE(verify(h, "whsec_test", R"({"a":1})", 1700000010, 300));
  EXPECT_TRUE(verify(h, "whsec_test", R"({"a":2})", 1700000010, 300).error().is(Errc::unauthorized)) << "tampered body";
  EXPECT_FALSE(verify(h, "whsec_other", R"({"a":1})", 1700000010, 300)) << "wrong secret";
  EXPECT_FALSE(verify(h, "whsec_test", R"({"a":1})", 1700001000, 300)) << "replayed after the tolerance";
  EXPECT_FALSE(verify("t=abc,v1=00", "whsec_test", "{}", 0, 300)) << "malformed";
  EXPECT_FALSE(verify("", "whsec_test", "{}", 0, 300));
}

TEST(Outbox, KeepsOrderAndStopsAtTheFirstRefusal) {
  Outbox ob;
  Payment p{"pay_1", "m42", Amount::from_minor(100, usd()), Amount::zero(usd()), Status::authorized, "ref", "", 1, false};
  ob.publish({"payment.authorized", p});
  p.status = Status::captured;
  ob.publish({"payment.captured", p});
  ob.publish({"payment.refunded", p});
  EXPECT_EQ(ob.pending(), 3u);

  std::vector<std::string> seen;
  auto took = ob.drain(10, [&](const OutboxMessage& m) {
    seen.push_back(m.type);
    return seen.size() < 2;  // refuse the second
  });
  EXPECT_EQ(took, 1u);
  EXPECT_EQ(ob.pending(), 2u) << "the refused message and everything after it stay";
  took = ob.drain(10, [&](const OutboxMessage& m) {
    seen.push_back(m.type);
    return true;
  });
  EXPECT_EQ(took, 2u);
  EXPECT_EQ(seen, (std::vector<std::string>{"payment.authorized", "payment.captured", "payment.captured", "payment.refunded"}));
}

TEST(Outbox, PayloadIsTheEventAsJson) {
  Outbox ob;
  Payment p{"pay_1", "m42", Amount::from_minor(1234, usd()), Amount::zero(usd()), Status::captured, "ref", "", 2, false};
  ob.publish({"payment.captured", p});
  (void)ob.drain(1, [](const OutboxMessage& m) {
    auto j = nlohmann::json::parse(m.payload);
    EXPECT_EQ(j["type"], "payment.captured");
    EXPECT_EQ(j["id"], "evt_1");
    EXPECT_EQ(j["data"]["amount"], "12.34");
    EXPECT_EQ(m.merchant, "m42");
    return true;
  });
}

struct DispatcherTest : ::testing::Test {
  MerchantDirectory merchants;
  FakePoster poster;
  Dispatcher d{merchants, poster, DispatcherConfig{4, 500ms, 10s, 7}};

  void SetUp() override {
    ASSERT_TRUE(merchants.add({"m42", "Shop", "", "https://shop.example/hooks", "whsec_m42", 0}));
    ASSERT_TRUE(merchants.add({"m7", "No hooks", "", "", "", 0}));
  }
  OutboxMessage msg(std::string merchant) { return {1, "payment.captured", std::move(merchant), R"({"id":"evt_1"})"}; }
};

TEST_F(DispatcherTest, DeliversSignedRequests) {
  d.enqueue(msg("m42"), at(1700000000));
  d.enqueue(msg("m7"), at(1700000000));
  EXPECT_EQ(d.queued(), 1u) << "a merchant without a webhook URL gets nothing";
  EXPECT_EQ(d.deliver_due(at(1700000000)), 1u);
  ASSERT_EQ(poster.calls.size(), 1u);
  const auto& c = poster.calls[0];
  EXPECT_EQ(c.url, "https://shop.example/hooks");
  EXPECT_EQ(c.headers.at("payd-event"), "payment.captured");
  EXPECT_EQ(c.headers.at("payd-delivery"), "dlv_1");
  EXPECT_TRUE(verify(c.headers.at("payd-signature"), "whsec_m42", c.body, 1700000000, 300))
      << "a merchant can verify what we send";
  EXPECT_EQ(d.delivered(), 1u);
  EXPECT_EQ(d.queued(), 0u);
}

TEST_F(DispatcherTest, RetriesWithBackoffThenDeadLetters) {
  poster.script = {500, -1, 503, 500};
  d.enqueue(msg("m42"), at(1000));
  auto now = at(1000);
  for (int attempt = 1; attempt <= 4; ++attempt) {
    ASSERT_EQ(d.deliver_due(now), 1u) << "attempt " << attempt;
    now += 11s;  // past any backoff (capped at 10s)
  }
  EXPECT_EQ(d.queued(), 0u);
  auto dead = d.dead_letters();
  ASSERT_EQ(dead.size(), 1u);
  EXPECT_EQ(dead[0].attempts, 4);
  EXPECT_EQ(dead[0].last_error, "HTTP 500");
}

TEST_F(DispatcherTest, NotDueYetMeansNotAttempted) {
  poster.script = {500};
  d.enqueue(msg("m42"), at(1000));
  EXPECT_EQ(d.deliver_due(at(1000)), 1u);
  EXPECT_EQ(d.deliver_due(at(1000)), 0u) << "the retry waits for its backoff";
  EXPECT_EQ(d.deliver_due(at(1011)), 1u);
  EXPECT_EQ(d.delivered(), 1u);
}

TEST_F(DispatcherTest, GoneIsPermanent) {
  poster.script = {410};
  d.enqueue(msg("m42"), at(1000));
  d.deliver_due(at(1000));
  EXPECT_EQ(d.dead_letters().size(), 1u) << "410 Gone: no retries";
}

TEST_F(DispatcherTest, BackoffIsCappedFullJitter) {
  for (int failures = 1; failures <= 10; ++failures) {
    std::chrono::milliseconds most{0};
    for (int i = 0; i < 200; ++i) most = std::max(most, d.backoff(failures));
    std::chrono::milliseconds cap = 500ms;
    for (int k = 1; k < failures; ++k) cap = std::min(cap * 2, std::chrono::milliseconds(10s));
    EXPECT_LE(most, cap) << failures << " failures";
    EXPECT_GT(most, cap / 2) << "jitter should use the whole range";
  }
}

TEST(Relay, MovesEveryEventFromTheServiceToWebhooks) {
  Ledger ledger;
  MerchantDirectory merchants;
  ASSERT_TRUE(merchants.add({"m42", "Shop", "", "https://shop.example/hooks", "whsec", 0}));
  FakeAcquirer bank;
  FixedRisk risk;
  Outbox outbox;
  PaymentService svc{ledger, merchants, bank, risk, outbox};
  FakePoster poster;
  Dispatcher d{merchants, poster};

  auto p = svc.create("m42", Amount::from_minor(500, usd()), "");
  ASSERT_TRUE(svc.capture("m42", p->id));
  EXPECT_EQ(relay_once(outbox, d, at(1)), 2u);
  EXPECT_EQ(outbox.pending(), 0u);
  d.deliver_due(at(1));
  ASSERT_EQ(poster.calls.size(), 2u);
  EXPECT_EQ(poster.calls[0].headers.at("payd-event"), "payment.authorized");
  EXPECT_EQ(poster.calls[1].headers.at("payd-event"), "payment.captured");
}
