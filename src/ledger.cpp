#include "payd/ledger.hpp"

#include <limits>
#include <mutex>
#include <set>

namespace payd {

std::int64_t Ledger::normal(const State& s, std::int64_t raw) noexcept {
  // raw is never the minimum int64 (checked when posting), so negating is safe.
  return s.account.kind == AccountKind::asset ? raw : -raw;
}

Result<void> Ledger::open(Account account) {
  if (account.id.empty()) return fail(Errc::bad_request, "account id is empty");
  std::unique_lock lock(mu_);
  if (accounts_.contains(account.id)) return fail(Errc::duplicate, "account " + account.id + " already exists");
  auto id = account.id;
  accounts_.emplace(std::move(id), State{std::move(account), 0, {}});
  return {};
}

Result<Account> Ledger::account(std::string_view id) const {
  std::shared_lock lock(mu_);
  auto it = accounts_.find(id);
  if (it == accounts_.end()) return fail(Errc::not_found, "no account " + std::string(id));
  return it->second.account;
}

Result<Entry> Ledger::post(std::string description, std::vector<Posting> postings) {
  if (postings.size() < 2) return fail(Errc::unbalanced, "an entry needs at least two postings");

  std::unique_lock lock(mu_);

  // Phase 1: check everything and compute every new balance, changing
  // nothing. A failure here leaves the ledger as it was.
  std::map<std::string, std::int64_t, std::less<>> sums;  // per currency
  std::map<std::string, std::int64_t, std::less<>> next;  // per account: new raw balance
  for (const auto& p : postings) {
    auto it = accounts_.find(p.account);
    if (it == accounts_.end()) return fail(Errc::not_found, "no account " + p.account);
    const auto& st = it->second;
    if (!(p.amount.currency() == st.account.currency)) {
      return fail(Errc::currency_mismatch, "posting in " + std::string(p.amount.currency().code()) + " to " +
                                               p.account + ", a " + std::string(st.account.currency.code()) + " account");
    }
    if (p.amount.is_zero()) return fail(Errc::invalid_amount, "zero posting to " + p.account);

    auto cur = std::string(p.amount.currency().code());
    auto sum = checked_add(sums[cur], p.amount.minor());
    if (!sum) return fail(sum.error());
    sums[cur] = *sum;

    auto n = next.try_emplace(p.account, st.raw).first;
    auto bal = checked_add(n->second, p.amount.minor());
    if (!bal || *bal == std::numeric_limits<std::int64_t>::min()) {
      return fail(Errc::overflow, "balance of " + p.account + " would overflow");
    }
    n->second = *bal;
  }
  for (const auto& [cur, sum] : sums) {
    if (sum != 0) return fail(Errc::unbalanced, "postings in " + cur + " sum to " + std::to_string(sum) + ", not zero");
  }
  for (const auto& [id, raw] : next) {
    const auto& st = accounts_.find(id)->second;
    if (st.account.no_overdraft && normal(st, raw) < 0) {
      return fail(Errc::insufficient_funds, "account " + id + " would be overdrawn");
    }
  }

  // Phase 2: apply. Nothing below can fail.
  Entry e{entries_.size() + 1, std::move(description), std::move(postings), std::chrono::system_clock::now()};
  const auto index = entries_.size();
  std::set<std::string_view> touched;
  for (const auto& p : e.postings) touched.insert(p.account);
  for (auto id : touched) {
    auto& st = accounts_.find(id)->second;
    st.raw = next.find(id)->second;
    st.entries.push_back(index);
  }
  entries_.push_back(e);
  return e;  // a copy: the caller can't reach the ledger's own entry
}

Result<Amount> Ledger::balance(std::string_view id) const {
  std::shared_lock lock(mu_);
  auto it = accounts_.find(id);
  if (it == accounts_.end()) return fail(Errc::not_found, "no account " + std::string(id));
  return Amount::from_minor(normal(it->second, it->second.raw), it->second.account.currency);
}

std::vector<Entry> Ledger::history(std::string_view id) const {
  std::shared_lock lock(mu_);
  std::vector<Entry> out;
  auto it = accounts_.find(id);
  if (it == accounts_.end()) return out;
  out.reserve(it->second.entries.size());
  for (auto i : it->second.entries) out.push_back(entries_[i]);
  return out;
}

}  // namespace payd
