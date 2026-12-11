#pragma once
// A double-entry ledger: every entry's postings sum to zero per currency,
// so money is never created or destroyed, only moved. The Go version is
// internal/ledger.
//
// Sign convention: a posting's amount is a debit when positive and a credit
// when negative. An account's balance is reported in its normal direction:
// assets as debits minus credits, liabilities and revenue as credits minus
// debits. A no-overdraft account's reported balance may never go below zero.

#include <chrono>
#include <cstdint>
#include <map>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <vector>

#include "payd/money.hpp"

namespace payd {

enum class AccountKind { asset, liability, revenue };

struct Account {
  std::string id;
  AccountKind kind = AccountKind::asset;
  Currency currency;
  bool no_overdraft = false;
};

struct Posting {
  std::string account;
  Amount amount;  // positive: debit; negative: credit
};

struct Entry {
  std::uint64_t id = 0;
  std::string description;
  std::vector<Posting> postings;
  std::chrono::system_clock::time_point at;
};

// Ledger is safe for concurrent use: posts are serialised, reads share.
class Ledger {
 public:
  Result<void> open(Account account);
  Result<Account> account(std::string_view id) const;

  // post validates and applies an entry, all or nothing: at least two
  // postings, known accounts, each posting in its account's currency, a
  // zero sum per currency, no overflowing balance, no overdraft. On any
  // failure nothing changes.
  Result<Entry> post(std::string description, std::vector<Posting> postings);

  Result<Amount> balance(std::string_view account) const;

  // history returns copies of the entries that touch the account, oldest
  // first.
  std::vector<Entry> history(std::string_view account) const;

 private:
  struct State {
    Account account;
    std::int64_t raw = 0;  // sum of postings: debits minus credits
    std::vector<std::size_t> entries;
  };
  static std::int64_t normal(const State& s, std::int64_t raw) noexcept;

  mutable std::shared_mutex mu_;
  std::map<std::string, State, std::less<>> accounts_;
  std::vector<Entry> entries_;
};

}  // namespace payd
