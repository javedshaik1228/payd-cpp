#pragma once
// Money as integer minor units plus an ISO 4217 currency, with arithmetic
// that refuses to overflow. The Go version is internal/money.
//
// Never a double: 0.1 + 0.2 isn't 0.3 in binary floating point, and a
// ledger that's off by a cent is wrong. Go wraps on signed overflow; C++
// makes it undefined behaviour, which is worse: the optimiser may assume it
// never happens. Either way, check before you add.

#include <compare>
#include <cstdint>
#include <string>
#include <string_view>

#include "payd/error.hpp"

namespace payd {

class Currency {
 public:
  // from_code accepts the currencies payd supports: USD, EUR, GBP, INR,
  // SAR, AED (2 decimals), JPY (0) and KWD, BHD (3).
  static Result<Currency> from_code(std::string_view code);

  std::string_view code() const noexcept { return {code_, 3}; }
  int minor_units() const noexcept { return minor_units_; }

  friend bool operator==(const Currency& a, const Currency& b) noexcept { return a.code() == b.code(); }

 private:
  Currency(std::string_view code, int minor_units) noexcept;
  char code_[3]{};
  int minor_units_ = 2;
};

class Amount {
 public:
  static Amount from_minor(std::int64_t minor, Currency currency) noexcept { return Amount(minor, currency); }
  static Amount zero(Currency currency) noexcept { return Amount(0, currency); }

  // parse reads a decimal string ("12.34", "-0.50", "1000") with at most the
  // currency's number of decimals. No exponents, no thousands separators,
  // no leading '+', and a '.' needs digits on both sides.
  static Result<Amount> parse(std::string_view text, Currency currency);

  std::int64_t minor() const noexcept { return minor_; }
  const Currency& currency() const noexcept { return currency_; }
  bool is_zero() const noexcept { return minor_ == 0; }
  bool is_negative() const noexcept { return minor_ < 0; }

  // Arithmetic fails with currency_mismatch or overflow instead of
  // returning a wrong number.
  Result<Amount> add(const Amount& other) const;
  Result<Amount> sub(const Amount& other) const;
  Result<Amount> neg() const;
  // percent_bps returns amount * bps / 10000, rounded half away from zero
  // (for fees: 290 bps is 2.90%).
  Result<Amount> percent_bps(std::int64_t bps) const;

  // format returns the decimal string, "12.34"; to_string adds the
  // currency, "12.34 USD".
  std::string format() const;
  std::string to_string() const;

  friend bool operator==(const Amount& a, const Amount& b) noexcept {
    return a.currency_ == b.currency_ && a.minor_ == b.minor_;
  }

 private:
  Amount(std::int64_t minor, Currency currency) noexcept : minor_(minor), currency_(currency) {}
  std::int64_t minor_;
  Currency currency_;
};

// checked_add and checked_sub are the overflow checks Amount uses, exposed
// for the ledger's running balances.
Result<std::int64_t> checked_add(std::int64_t a, std::int64_t b);
Result<std::int64_t> checked_sub(std::int64_t a, std::int64_t b);

}  // namespace payd
