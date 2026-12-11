// Milestone 3: merchants and the payment service.
#include <gtest/gtest.h>

#include <thread>
#include <vector>

#include "fakes.hpp"
#include "payd/payment.hpp"

using namespace payd;
using payd::test::FakeAcquirer;
using payd::test::FixedRisk;
using payd::test::RecordingSink;

namespace {

Currency usd() { return Currency::from_code("USD").value(); }
Amount dollars(std::int64_t cents) { return Amount::from_minor(cents, usd()); }

struct Env : ::testing::Test {
  Ledger ledger;
  MerchantDirectory merchants;
  FakeAcquirer bank;
  FixedRisk risk;
  RecordingSink sink;
  PaymentService svc{ledger, merchants, bank, risk, sink};

  void SetUp() override {
    ASSERT_TRUE(merchants.add({"m42", "Test shop", "", "", "", 290}));
    ASSERT_TRUE(merchants.add({"m7", "Other shop", "", "", "", 0}));
  }
  Payment captured(std::int64_t cents, std::string_view merchant = "m42") {
    auto p = svc.create(merchant, dollars(cents), "");
    EXPECT_TRUE(p);
    auto c = svc.capture(merchant, p->id);
    EXPECT_TRUE(c) << c.error().message;
    return *c;
  }
  std::int64_t balance(const std::string& account) { return ledger.balance(account)->minor(); }
};

}  // namespace

TEST(StateMachine, AllowsOnlyTheDocumentedTransitions) {
  EXPECT_TRUE(can_transition(Status::pending, Status::authorized));
  EXPECT_TRUE(can_transition(Status::authorized, Status::captured));
  EXPECT_TRUE(can_transition(Status::authorized, Status::voided));
  EXPECT_TRUE(can_transition(Status::captured, Status::refunded));
  EXPECT_FALSE(can_transition(Status::pending, Status::captured));
  EXPECT_FALSE(can_transition(Status::voided, Status::captured));
  EXPECT_FALSE(can_transition(Status::refunded, Status::captured));
  EXPECT_FALSE(can_transition(Status::declined, Status::authorized));
}

TEST(Merchants, AddGetAndKeyLookup) {
  MerchantDirectory d;
  ASSERT_TRUE(d.add({"m1", "One", "hash1", "", "", 100}));
  EXPECT_TRUE(d.add({"m1", "Again", "", "", "", 0}).error().is(Errc::duplicate));
  EXPECT_TRUE(d.add({"m2", "Two", "hash1", "", "", 0}).error().is(Errc::duplicate)) << "keys are unique";
  EXPECT_TRUE(d.add({"m3", "Bad fee", "", "", "", 10001}).error().is(Errc::bad_request));
  EXPECT_EQ(d.by_key_hash("hash1")->id, "m1");
  EXPECT_TRUE(d.by_key_hash("nope").error().is(Errc::unauthorized));
  EXPECT_TRUE(d.get("m9").error().is(Errc::not_found));
}

TEST_F(Env, CreateAuthorizesAndPublishes) {
  auto p = svc.create("m42", dollars(1000), "");
  ASSERT_TRUE(p) << p.error().message;
  EXPECT_EQ(p->status, Status::authorized);
  EXPECT_EQ(p->acquirer_ref, "ref_" + p->id);
  EXPECT_FALSE(p->busy);
  EXPECT_EQ(sink.types(), std::vector<std::string>{"payment.authorized"});
  EXPECT_EQ(bank.keys.at(0), p->id + "/authorize") << "every bank call carries an idempotency key";
}

TEST_F(Env, CreateValidates) {
  EXPECT_TRUE(svc.create("m42", dollars(0), "").error().is(Errc::invalid_amount));
  EXPECT_TRUE(svc.create("m42", dollars(-5), "").error().is(Errc::invalid_amount));
  EXPECT_TRUE(svc.create("nobody", dollars(5), "").error().is(Errc::not_found));
}

TEST_F(Env, RiskAndTheBankCanSayNo) {
  risk.value = 85;
  auto risky = svc.create("m42", dollars(1000), "");
  ASSERT_TRUE(risky);
  EXPECT_EQ(risky->status, Status::declined);
  EXPECT_EQ(bank.authorizations, 0) << "declined by risk: the bank is never asked";

  risk.value = 10;
  bank.decline_next = true;
  EXPECT_EQ(svc.create("m42", dollars(1000), "")->status, Status::declined);

  bank.unavailable = true;
  auto down = svc.create("m42", dollars(1000), "");
  EXPECT_EQ(down->status, Status::failed);

  bank.unavailable = false;
  risk.broken = true;
  EXPECT_EQ(svc.create("m42", dollars(1000), "")->status, Status::failed) << "no risk answer: fail closed";
  EXPECT_EQ(sink.types(), (std::vector<std::string>{"payment.declined", "payment.declined", "payment.failed", "payment.failed"}));
}

TEST_F(Env, IdempotencyKeyReturnsTheSamePayment) {
  auto a = svc.create("m42", dollars(1000), "key-1");
  auto b = svc.create("m42", dollars(1000), "key-1");
  ASSERT_TRUE(a);
  ASSERT_TRUE(b);
  EXPECT_EQ(a->id, b->id);
  EXPECT_EQ(bank.authorizations, 1);
  EXPECT_TRUE(svc.create("m42", dollars(999), "key-1").error().is(Errc::idempotency_mismatch));
  auto other = svc.create("m7", dollars(1000), "key-1");
  EXPECT_NE(other->id, a->id) << "keys are per merchant";
}

TEST_F(Env, CapturePostsTheMoneyWithTheFee) {
  auto p = captured(10000);
  EXPECT_EQ(p.status, Status::captured);
  const auto c = usd();
  EXPECT_EQ(balance(PaymentService::receivable_account(c)), 10000);
  EXPECT_EQ(balance(PaymentService::merchant_account("m42", c)), 9710);
  EXPECT_EQ(balance(PaymentService::fees_account(c)), 290);
  auto again = svc.capture("m42", p.id);
  EXPECT_TRUE(again.error().is(Errc::invalid_state));
}

TEST_F(Env, CaptureFailureLeavesThePaymentAuthorized) {
  auto p = svc.create("m42", dollars(1000), "");
  bank.unavailable = true;
  EXPECT_TRUE(svc.capture("m42", p->id).error().is(Errc::unavailable));
  auto now = svc.get("m42", p->id);
  EXPECT_EQ(now->status, Status::authorized);
  EXPECT_FALSE(now->busy);
  bank.unavailable = false;
  EXPECT_TRUE(svc.capture("m42", p->id)) << "and it can be retried";
}

TEST_F(Env, VoidReleasesAnAuthorization) {
  auto p = svc.create("m42", dollars(1000), "");
  auto v = svc.void_payment("m42", p->id);
  ASSERT_TRUE(v);
  EXPECT_EQ(v->status, Status::voided);
  EXPECT_TRUE(svc.capture("m42", p->id).error().is(Errc::invalid_state));
}

TEST_F(Env, PartialAndFullRefunds) {
  // m7 pays no fee, so its balance covers a full refund.
  auto p = captured(10000, "m7");
  auto r1 = svc.refund("m7", p.id, dollars(4000));
  ASSERT_TRUE(r1) << r1.error().message;
  EXPECT_EQ(r1->status, Status::captured);
  EXPECT_EQ(r1->refunded.minor(), 4000);
  EXPECT_TRUE(svc.refund("m7", p.id, dollars(6001)).error().is(Errc::invalid_amount));
  auto r2 = svc.refund("m7", p.id, dollars(6000));
  ASSERT_TRUE(r2) << r2.error().message;
  EXPECT_EQ(r2->status, Status::refunded);
  EXPECT_EQ(balance(PaymentService::merchant_account("m7", usd())), 0);
  EXPECT_TRUE(svc.refund("m7", p.id, dollars(1)).error().is(Errc::invalid_state));
}

TEST_F(Env, RefundNeedsTheMerchantsBalance) {
  // $100 captured with a $2.90 fee leaves $97.10: a full $100 refund can't
  // be covered by this merchant's balance alone.
  auto p = captured(10000);
  auto r = svc.refund("m42", p.id, dollars(10000));
  ASSERT_FALSE(r);
  EXPECT_TRUE(r.error().is(Errc::insufficient_funds));
  EXPECT_EQ(bank.refunds, 0) << "checked before asking the bank";
}

TEST_F(Env, RefundIsReversedWhenTheBankFails) {
  auto p = captured(10000);
  const auto merchant = PaymentService::merchant_account("m42", usd());
  bank.unavailable = true;
  EXPECT_TRUE(svc.refund("m42", p.id, dollars(1000)).error().is(Errc::unavailable));
  EXPECT_EQ(balance(merchant), 9710) << "the ledger hold is put back";
  EXPECT_EQ(svc.get("m42", p.id)->refunded.minor(), 0);
}

TEST_F(Env, OtherMerchantsCannotSeeOrTouchAPayment) {
  auto p = svc.create("m42", dollars(1000), "");
  EXPECT_TRUE(svc.get("m7", p->id).error().is(Errc::not_found));
  EXPECT_TRUE(svc.capture("m7", p->id).error().is(Errc::not_found));
}

TEST_F(Env, ConcurrentCapturesCallTheBankOnce) {
  auto p = svc.create("m42", dollars(1000), "");
  std::vector<std::thread> ts;
  std::atomic<int> ok{0}, conflict{0}, invalid{0};
  for (int i = 0; i < 16; ++i) {
    ts.emplace_back([&] {
      auto r = svc.capture("m42", p->id);
      if (r) ++ok;
      else if (r.error().is(Errc::conflict)) ++conflict;
      else if (r.error().is(Errc::invalid_state)) ++invalid;
    });
  }
  for (auto& t : ts) t.join();
  EXPECT_EQ(ok.load(), 1);
  EXPECT_EQ(ok + conflict + invalid, 16);
  EXPECT_EQ(bank.captures.load(), 1) << "busy marking keeps a second capture away from the bank";
  EXPECT_EQ(balance(PaymentService::receivable_account(usd())), 1000) << "captured once in the ledger too";
}
