#include "payd/money.hpp"

#include <array>
#include <limits>

namespace payd {

namespace {

struct Known {
  std::string_view code;
  int minor_units;
};

constexpr std::array<Known, 9> kCurrencies{{
    {"USD", 2}, {"EUR", 2}, {"GBP", 2}, {"INR", 2}, {"SAR", 2},
    {"AED", 2}, {"JPY", 0}, {"KWD", 3}, {"BHD", 3},
}};

constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();

std::int64_t pow10(int n) {
  std::int64_t p = 1;
  for (int i = 0; i < n; ++i) p *= 10;
  return p;
}

}  // namespace

Currency::Currency(std::string_view code, int minor_units) noexcept : minor_units_(minor_units) {
  for (std::size_t i = 0; i < 3 && i < code.size(); ++i) code_[i] = code[i];
}

Result<Currency> Currency::from_code(std::string_view code) {
  for (const auto& k : kCurrencies) {
    if (k.code == code) return Currency(k.code, k.minor_units);
  }
  return fail(Errc::unknown_currency, "unknown currency \"" + std::string(code) + "\"");
}

// Checking before the operation is the only portable way: signed overflow
// is undefined behaviour in C++, so testing the result afterwards is too
// late. (GCC and Clang have __builtin_add_overflow; MSVC doesn't.)
Result<std::int64_t> checked_add(std::int64_t a, std::int64_t b) {
  if ((b > 0 && a > kMax - b) || (b < 0 && a < kMin - b)) {
    return fail(Errc::overflow, "amount overflow: " + std::to_string(a) + " + " + std::to_string(b));
  }
  return a + b;
}

Result<std::int64_t> checked_sub(std::int64_t a, std::int64_t b) {
  if ((b < 0 && a > kMax + b) || (b > 0 && a < kMin + b)) {
    return fail(Errc::overflow, "amount overflow: " + std::to_string(a) + " - " + std::to_string(b));
  }
  return a - b;
}

Result<Amount> Amount::parse(std::string_view text, Currency currency) {
  auto bad = [&](std::string why) {
    return fail(Errc::invalid_amount, "invalid amount \"" + std::string(text) + "\": " + why);
  };
  if (text.empty()) return bad("empty");
  bool negative = false;
  std::size_t i = 0;
  if (text[0] == '-') {
    negative = true;
    i = 1;
  }
  const auto dot = text.find('.', i);
  const auto whole = text.substr(i, dot == std::string_view::npos ? std::string_view::npos : dot - i);
  const auto frac = dot == std::string_view::npos ? std::string_view{} : text.substr(dot + 1);
  if (whole.empty()) return bad("no digits before the point");
  if (dot != std::string_view::npos && frac.empty()) return bad("no digits after the point");
  if (frac.size() > static_cast<std::size_t>(currency.minor_units())) {
    return bad(std::string(currency.code()) + " has " + std::to_string(currency.minor_units()) + " decimals");
  }

  // Accumulate as a negative number: kMin has no positive counterpart, so
  // this is the only way "-9223372036854775808" parses.
  std::int64_t v = 0;
  auto digit = [&](char c) -> Result<void> {
    if (c < '0' || c > '9') return bad("not a digit: '" + std::string(1, c) + "'");
    const auto d = static_cast<std::int64_t>(c - '0');
    if (v < (kMin + d) / 10) return fail(Errc::overflow, "amount \"" + std::string(text) + "\" is too large");
    v = v * 10 - d;
    return {};
  };
  for (char c : whole) {
    if (auto r = digit(c); !r) return fail(r.error());
  }
  for (char c : frac) {
    if (auto r = digit(c); !r) return fail(r.error());
  }
  for (auto pad = frac.size(); pad < static_cast<std::size_t>(currency.minor_units()); ++pad) {
    if (auto r = digit('0'); !r) return fail(r.error());
  }
  if (!negative) {
    if (v == kMin) return fail(Errc::overflow, "amount \"" + std::string(text) + "\" is too large");
    v = -v;
  }
  return Amount(v, currency);
}

Result<Amount> Amount::add(const Amount& other) const {
  if (!(currency_ == other.currency_)) {
    return fail(Errc::currency_mismatch, std::string(currency_.code()) + " + " + std::string(other.currency_.code()));
  }
  auto sum = checked_add(minor_, other.minor_);
  if (!sum) return fail(sum.error());
  return Amount(*sum, currency_);
}

Result<Amount> Amount::sub(const Amount& other) const {
  if (!(currency_ == other.currency_)) {
    return fail(Errc::currency_mismatch, std::string(currency_.code()) + " - " + std::string(other.currency_.code()));
  }
  auto diff = checked_sub(minor_, other.minor_);
  if (!diff) return fail(diff.error());
  return Amount(*diff, currency_);
}

Result<Amount> Amount::neg() const {
  if (minor_ == kMin) return fail(Errc::overflow, "cannot negate the smallest amount");
  return Amount(-minor_, currency_);
}

Result<Amount> Amount::percent_bps(std::int64_t bps) const {
  if (bps < 0 || bps > 10000) return fail(Errc::invalid_amount, "bps must be 0..10000");
  // minor * bps can overflow; split minor into quotient and remainder by
  // 10000 so every intermediate stays in range.
  const std::int64_t q = minor_ / 10000;
  const std::int64_t r = minor_ % 10000;
  std::int64_t whole = q * bps;  // |q| <= kMax/10000, bps <= 10000: fits
  std::int64_t part = r * bps;   // |r| < 10000: fits
  std::int64_t rounded = part / 10000;
  const std::int64_t rest = part % 10000;
  if (rest >= 5000) ++rounded;
  if (rest <= -5000) --rounded;
  auto total = checked_add(whole, rounded);
  if (!total) return fail(total.error());
  return Amount(*total, currency_);
}

std::string Amount::format() const {
  const int d = currency_.minor_units();
  // Work in unsigned so kMin's magnitude is representable.
  const bool negative = minor_ < 0;
  const auto mag = negative ? static_cast<std::uint64_t>(-(minor_ + 1)) + 1u : static_cast<std::uint64_t>(minor_);
  const auto unit = static_cast<std::uint64_t>(pow10(d));
  std::string out = negative ? "-" : "";
  out += std::to_string(mag / unit);
  if (d > 0) {
    std::string frac = std::to_string(mag % unit);
    out += '.';
    out.append(static_cast<std::size_t>(d) - frac.size(), '0');
    out += frac;
  }
  return out;
}

std::string Amount::to_string() const { return format() + " " + std::string(currency_.code()); }

}  // namespace payd
