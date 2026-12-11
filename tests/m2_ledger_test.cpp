// Milestone 2: the ledger. Mirrors internal/ledger's tests in the Go course.
#include <gtest/gtest.h>

#include <limits>
#include <thread>
#include <vector>

#include "payd/ledger.hpp"

using namespace payd;

namespace {

Currency usd() { return Currency::from_code("USD").value(); }
Currency eur() { return Currency::from_code("EUR").value(); }
Amount dollars(std::int64_t cents) { return Amount::from_minor(cents, usd()); }

// Opens a receivable (asset), a merchant (liability, no overdraft) and fees
// (revenue), all in USD. A Ledger holds a mutex, so it can't be returned by
// value: set one up in place instead.
void books(Ledger& l) {
  EXPECT_TRUE(l.open({"receivable", AccountKind::asset, usd(), false}));
  EXPECT_TRUE(l.open({"merchant", AccountKind::liability, usd(), true}));
  EXPECT_TRUE(l.open({"fees", AccountKind::revenue, usd(), false}));
}

}  // namespace

TEST(Ledger, OpenRefusesDuplicates) {
  Ledger l;
  ASSERT_TRUE(l.open({"a", AccountKind::asset, usd(), false}));
  auto again = l.open({"a", AccountKind::asset, usd(), false});
  ASSERT_FALSE(again);
  EXPECT_TRUE(again.error().is(Errc::duplicate));
  EXPECT_TRUE(l.account("nope").error().is(Errc::not_found));
}

TEST(Ledger, PostMovesMoneyAndReportsNormalBalances) {
  Ledger l;
  books(l);
  // A $100 capture with a $2.90 fee: debit receivable, credit the merchant
  // and fees.
  auto e = l.post("capture", {{"receivable", dollars(10000)}, {"merchant", dollars(-9710)}, {"fees", dollars(-290)}});
  ASSERT_TRUE(e) << e.error().message;
  EXPECT_EQ(e->id, 1u);
  EXPECT_EQ(l.balance("receivable")->minor(), 10000);
  EXPECT_EQ(l.balance("merchant")->minor(), 9710) << "a liability's credits show as a positive balance";
  EXPECT_EQ(l.balance("fees")->minor(), 290);
}

TEST(Ledger, PostRejectsUnbalancedAndMalformedEntries) {
  Ledger l;
  books(l);
  auto one = l.post("one", {{"receivable", dollars(1)}});
  EXPECT_TRUE(one.error().is(Errc::unbalanced));
  auto off = l.post("off by one", {{"receivable", dollars(100)}, {"merchant", dollars(-99)}});
  EXPECT_TRUE(off.error().is(Errc::unbalanced));
  auto unknown = l.post("x", {{"receivable", dollars(1)}, {"nobody", dollars(-1)}});
  EXPECT_TRUE(unknown.error().is(Errc::not_found));
  auto euro = l.post("x", {{"receivable", Amount::from_minor(1, eur())}, {"merchant", Amount::from_minor(-1, eur())}});
  EXPECT_TRUE(euro.error().is(Errc::currency_mismatch));
  auto zero = l.post("x", {{"receivable", dollars(0)}, {"fees", dollars(0)}});
  EXPECT_TRUE(zero.error().is(Errc::invalid_amount));
  EXPECT_TRUE(l.history("receivable").empty()) << "failed posts leave no trace";
}

TEST(Ledger, NoOverdraftAccountsCannotGoNegative) {
  Ledger l;
  books(l);
  ASSERT_TRUE(l.post("capture", {{"receivable", dollars(500)}, {"merchant", dollars(-500)}}));
  // A refund of $6 against a $5 balance.
  auto refund = l.post("refund", {{"merchant", dollars(600)}, {"receivable", dollars(-600)}});
  ASSERT_FALSE(refund);
  EXPECT_TRUE(refund.error().is(Errc::insufficient_funds));
  EXPECT_EQ(l.balance("merchant")->minor(), 500);
  EXPECT_TRUE(l.post("refund", {{"merchant", dollars(500)}, {"receivable", dollars(-500)}}));
  EXPECT_EQ(l.balance("merchant")->minor(), 0);
}

TEST(Ledger, PostIsAllOrNothingOnBalanceOverflow) {
  Ledger l;
  books(l);
  ASSERT_TRUE(l.open({"big", AccountKind::asset, usd(), false}));
  ASSERT_TRUE(l.open({"other", AccountKind::liability, usd(), false}));
  const auto max = std::numeric_limits<std::int64_t>::max();
  ASSERT_TRUE(l.post("fill", {{"big", dollars(max)}, {"other", dollars(-max)}}));
  // receivable changes first in this entry; big then overflows. Neither may
  // change.
  auto e = l.post("overflow", {{"receivable", dollars(1)}, {"big", dollars(1)}, {"fees", dollars(-2)}});
  ASSERT_FALSE(e);
  EXPECT_TRUE(e.error().is(Errc::overflow));
  EXPECT_EQ(l.balance("receivable")->minor(), 0);
  EXPECT_EQ(l.balance("big")->minor(), max);
}

TEST(Ledger, HistoryReturnsCopiesInOrder) {
  Ledger l;
  books(l);
  ASSERT_TRUE(l.post("first", {{"receivable", dollars(100)}, {"merchant", dollars(-100)}}));
  ASSERT_TRUE(l.post("fee", {{"receivable", dollars(5)}, {"fees", dollars(-5)}}));
  ASSERT_TRUE(l.post("second", {{"receivable", dollars(200)}, {"merchant", dollars(-200)}}));
  auto h = l.history("merchant");
  ASSERT_EQ(h.size(), 2u);
  EXPECT_EQ(h[0].description, "first");
  EXPECT_EQ(h[1].description, "second");
  h[0].postings.clear();
  EXPECT_EQ(l.history("merchant")[0].postings.size(), 2u) << "history must not expose the ledger's own entries";
}

TEST(Ledger, ConcurrentPostsKeepTheBooksBalanced) {
  Ledger l;
  books(l);
  constexpr int kThreads = 8, kPosts = 500;
  std::vector<std::thread> ts;
  for (int t = 0; t < kThreads; ++t) {
    ts.emplace_back([&l, t] {
      for (int i = 0; i < kPosts; ++i) {
        if ((i + t) % 2 == 0) {
          (void)l.post("in", {{"receivable", dollars(10)}, {"merchant", dollars(-10)}});
        } else {
          (void)l.post("out", {{"merchant", dollars(10)}, {"receivable", dollars(-10)}});  // may be refused
        }
        (void)l.balance("merchant");
      }
    });
  }
  for (auto& t : ts) t.join();
  EXPECT_EQ(l.balance("receivable")->minor(), l.balance("merchant")->minor()) << "every entry balanced";
  EXPECT_GE(l.balance("merchant")->minor(), 0);
}
