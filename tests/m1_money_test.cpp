// Milestone 1: money. Mirrors internal/money's tests in the Go course.
#include <gtest/gtest.h>

#include <cstdint>
#include <limits>

#include "payd/money.hpp"

using payd::Amount;
using payd::Currency;
using payd::Errc;

namespace {

Currency cur(std::string_view code) { return Currency::from_code(code).value(); }

constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();

}  // namespace

TEST(Currency, KnownCodesAndTheirDecimals) {
  EXPECT_EQ(cur("USD").minor_units(), 2);
  EXPECT_EQ(cur("JPY").minor_units(), 0);
  EXPECT_EQ(cur("KWD").minor_units(), 3);
  EXPECT_EQ(cur("INR").code(), "INR");
  auto bad = Currency::from_code("XYZ");
  ASSERT_FALSE(bad);
  EXPECT_TRUE(bad.error().is(Errc::unknown_currency));
  EXPECT_FALSE(Currency::from_code("usd")) << "codes are upper case";
}

TEST(Amount, ParseAndFormatRoundTrip) {
  struct Case {
    std::string_view text, code;
    std::int64_t minor;
    std::string_view formatted;
  };
  const Case cases[] = {
      {"12.34", "USD", 1234, "12.34"},  {"12.3", "USD", 1230, "12.30"},  {"12", "USD", 1200, "12.00"},
      {"-0.05", "USD", -5, "-0.05"},    {"0", "USD", 0, "0.00"},         {"1500", "JPY", 1500, "1500"},
      {"1.234", "KWD", 1234, "1.234"},  {"0.001", "BHD", 1, "0.001"},
  };
  for (const auto& c : cases) {
    auto a = Amount::parse(c.text, cur(c.code));
    ASSERT_TRUE(a) << c.text << ": " << a.error().message;
    EXPECT_EQ(a->minor(), c.minor) << c.text;
    EXPECT_EQ(a->format(), c.formatted) << c.text;
  }
  EXPECT_EQ(Amount::from_minor(1234, cur("USD")).to_string(), "12.34 USD");
}

TEST(Amount, ParseRejectsMalformedInput) {
  const std::string_view bad[] = {"", "-", "abc", "1.", ".5", "1.2.3", "+1", "1e5", "1,000", "12.345", " 1", "1 "};
  for (auto text : bad) {
    auto a = Amount::parse(text, cur("USD"));
    ASSERT_FALSE(a) << "\"" << text << "\" should not parse";
    EXPECT_TRUE(a.error().is(Errc::invalid_amount)) << text << ": " << a.error().message;
  }
  auto yen = Amount::parse("1.5", cur("JPY"));
  ASSERT_FALSE(yen);
  EXPECT_TRUE(yen.error().is(Errc::invalid_amount)) << "JPY has no minor units";
}

TEST(Amount, ParseDetectsOverflowAtTheEdges) {
  // 2^63 - 1 minor units, and one more.
  auto max = Amount::parse("92233720368547758.07", cur("USD"));
  ASSERT_TRUE(max);
  EXPECT_EQ(max->minor(), kMax);
  auto min = Amount::parse("-92233720368547758.08", cur("USD"));
  ASSERT_TRUE(min) << "the most negative value has no positive twin, but it parses";
  EXPECT_EQ(min->minor(), kMin);
  EXPECT_EQ(min->format(), "-92233720368547758.08");
  for (auto text : {"92233720368547758.08", "99999999999999999999", "-92233720368547758.09"}) {
    auto a = Amount::parse(text, cur("USD"));
    ASSERT_FALSE(a) << text;
    EXPECT_TRUE(a.error().is(Errc::overflow)) << text;
  }
}

TEST(Amount, AddAndSubRefuseToOverflow) {
  const auto usd = cur("USD");
  auto sum = Amount::from_minor(100, usd).add(Amount::from_minor(23, usd));
  ASSERT_TRUE(sum);
  EXPECT_EQ(sum->minor(), 123);

  auto over = Amount::from_minor(kMax, usd).add(Amount::from_minor(1, usd));
  ASSERT_FALSE(over);
  EXPECT_TRUE(over.error().is(Errc::overflow));
  auto under = Amount::from_minor(kMin, usd).sub(Amount::from_minor(1, usd));
  ASSERT_FALSE(under);
  EXPECT_TRUE(under.error().is(Errc::overflow));
  auto neg = Amount::from_minor(kMin, usd).neg();
  ASSERT_FALSE(neg);
  EXPECT_TRUE(neg.error().is(Errc::overflow)) << "-INT64_MIN doesn't exist";
  EXPECT_TRUE(Amount::from_minor(kMax, usd).sub(Amount::from_minor(-1, usd)).error().is(Errc::overflow));
}

TEST(Amount, MixingCurrenciesIsAnError) {
  auto r = Amount::from_minor(1, cur("USD")).add(Amount::from_minor(1, cur("EUR")));
  ASSERT_FALSE(r);
  EXPECT_TRUE(r.error().is(Errc::currency_mismatch));
  EXPECT_FALSE(Amount::from_minor(1, cur("USD")) == Amount::from_minor(1, cur("EUR")));
}

TEST(Amount, PercentBpsRoundsHalfAwayFromZero) {
  const auto usd = cur("USD");
  EXPECT_EQ(Amount::from_minor(10000, usd).percent_bps(290)->minor(), 290);   // 2.90% of 100.00
  EXPECT_EQ(Amount::from_minor(1234, usd).percent_bps(290)->minor(), 36);     // 35.786 -> 36
  EXPECT_EQ(Amount::from_minor(50, usd).percent_bps(100)->minor(), 1);        // 0.5 -> 1
  EXPECT_EQ(Amount::from_minor(-50, usd).percent_bps(100)->minor(), -1);      // -0.5 -> -1
  EXPECT_EQ(Amount::from_minor(kMax, usd).percent_bps(10000)->minor(), kMax); // no overflow inside
  EXPECT_FALSE(Amount::from_minor(1, usd).percent_bps(10001));
}

TEST(Result, ValueOnAnErrorThrows) {
  auto r = Amount::parse("nope", cur("USD"));
  EXPECT_THROW((void)r.value(), payd::BadResultAccess);
}
