#include "payd/payment.hpp"

#include <cstdio>
#include <functional>

namespace payd {

std::string_view to_string(Status s) noexcept {
  switch (s) {
    case Status::pending: return "pending";
    case Status::authorized: return "authorized";
    case Status::captured: return "captured";
    case Status::refunded: return "refunded";
    case Status::voided: return "voided";
    case Status::declined: return "declined";
    case Status::failed: return "failed";
  }
  return "unknown";
}

bool can_transition(Status from, Status to) noexcept {
  switch (from) {
    case Status::pending: return to == Status::authorized || to == Status::declined || to == Status::failed;
    case Status::authorized: return to == Status::captured || to == Status::voided;
    case Status::captured: return to == Status::refunded;
    default: return false;  // refunded, voided, declined and failed are final
  }
}

PaymentService::PaymentService(Ledger& ledger, MerchantDirectory& merchants, Acquirer& acquirer, RiskEngine& risk,
                               EventSink& events, ServiceConfig cfg)
    : ledger_(ledger), merchants_(merchants), acquirer_(acquirer), risk_(risk), events_(events), cfg_(cfg) {}

std::string PaymentService::merchant_account(std::string_view merchant, const Currency& c) {
  return "merchant:" + std::string(merchant) + ":" + std::string(c.code());
}
std::string PaymentService::receivable_account(const Currency& c) { return "receivable:" + std::string(c.code()); }
std::string PaymentService::fees_account(const Currency& c) { return "fees:" + std::string(c.code()); }

void PaymentService::ensure_accounts(std::string_view merchant, const Currency& c) {
  // open fails with Errc::duplicate when the account exists, which is fine.
  (void)ledger_.open({receivable_account(c), AccountKind::asset, c, false});
  (void)ledger_.open({fees_account(c), AccountKind::revenue, c, false});
  (void)ledger_.open({merchant_account(merchant, c), AccountKind::liability, c, true});
}

Result<Payment> PaymentService::create(std::string_view merchant, const Amount& amount, std::string_view key) {
  if (amount.minor() <= 0) return fail(Errc::invalid_amount, "amount must be positive");
  auto m = merchants_.get(merchant);
  if (!m) return fail(m.error());

  // Claim the idempotency key and the payment ID under the lock; do the slow
  // work (risk, bank) outside it.
  std::string id;
  {
    std::lock_guard lock(mu_);
    if (!key.empty()) {
      auto k = std::string(merchant) + '\n' + std::string(key);
      if (auto it = by_key_.find(k); it != by_key_.end()) {
        const auto& p = payments_.find(it->second)->second;
        if (!(p.amount == amount)) {
          return fail(Errc::idempotency_mismatch, "idempotency key reused with a different amount");
        }
        if (p.busy) return fail(Errc::conflict, "the original request is still in progress");
        return p;
      }
      char buf[32];
      std::snprintf(buf, sizeof buf, "pay_%06llu", static_cast<unsigned long long>(next_id_++));
      id = buf;
      by_key_.emplace(std::move(k), id);
    } else {
      char buf[32];
      std::snprintf(buf, sizeof buf, "pay_%06llu", static_cast<unsigned long long>(next_id_++));
      id = buf;
    }
    payments_.emplace(id, Payment{id, std::string(merchant), amount, Amount::zero(amount.currency()),
                                  Status::pending, {}, {}, 1, true});
  }

  Payment snapshot = get(merchant, id).value();
  auto score = risk_.score(snapshot);
  if (!score) {
    // Fail closed: without a risk answer, don't take the payment.
    return finish(id, [&](Payment& p) { p.status = Status::failed; p.reason = "risk unavailable: " + score.error().message; },
                  "payment.failed");
  }
  if (*score >= cfg_.decline_at) {
    return finish(id, [&](Payment& p) { p.status = Status::declined; p.reason = "risk score " + std::to_string(*score); },
                  "payment.declined");
  }
  auto ref = acquirer_.authorize(snapshot, id + "/authorize");
  if (!ref) {
    const bool declined = ref.error().is(Errc::declined);
    return finish(id,
                  [&](Payment& p) {
                    p.status = declined ? Status::declined : Status::failed;
                    p.reason = ref.error().message;
                  },
                  declined ? "payment.declined" : "payment.failed");
  }
  return finish(id, [&](Payment& p) { p.status = Status::authorized; p.acquirer_ref = *ref; }, "payment.authorized");
}

Result<Payment> PaymentService::get(std::string_view merchant, std::string_view id) const {
  std::lock_guard lock(mu_);
  auto it = payments_.find(id);
  // Another merchant's payment is "not found", never "forbidden": its
  // existence is none of their business.
  if (it == payments_.end() || it->second.merchant != merchant) {
    return fail(Errc::not_found, "no payment " + std::string(id));
  }
  return it->second;
}

// begin checks the payment is in state want and not busy, marks it busy,
// and returns a snapshot to work from.
Result<Payment> PaymentService::begin(std::string_view merchant, std::string_view id, Status want) {
  std::lock_guard lock(mu_);
  auto it = payments_.find(id);
  if (it == payments_.end() || it->second.merchant != merchant) {
    return fail(Errc::not_found, "no payment " + std::string(id));
  }
  auto& p = it->second;
  if (p.busy) return fail(Errc::conflict, "payment " + p.id + " is being changed by another request");
  if (p.status != want) {
    return fail(Errc::invalid_state, "payment " + p.id + " is " + std::string(to_string(p.status)) +
                                         ", not " + std::string(to_string(want)));
  }
  p.busy = true;
  return p;
}

// finish applies change, clears busy, bumps the version and publishes the
// event, all under the lock so events leave in the order changes happened.
Payment PaymentService::finish(const std::string& id, const std::function<void(Payment&)>& change, const char* event) {
  std::lock_guard lock(mu_);
  auto& p = payments_.find(id)->second;
  change(p);
  p.busy = false;
  ++p.version;
  events_.publish(Event{event, p});
  return p;
}

void PaymentService::release(const std::string& id) {
  std::lock_guard lock(mu_);
  payments_.find(id)->second.busy = false;
}

Result<Payment> PaymentService::capture(std::string_view merchant, std::string_view id) {
  auto p = begin(merchant, id, Status::authorized);
  if (!p) return fail(p.error());
  if (auto r = acquirer_.capture(p->acquirer_ref, p->amount, p->id + "/capture"); !r) {
    release(p->id);
    return fail(r.error());
  }

  // The bank has the money: record it. Debit what the bank owes us, credit
  // the merchant with the amount less our fee, and the fee to revenue.
  const auto& c = p->amount.currency();
  ensure_accounts(merchant, c);
  auto fee = p->amount.percent_bps(merchants_.get(merchant)->fee_bps);
  auto net = fee ? p->amount.sub(*fee) : fee;
  std::vector<Posting> postings{{receivable_account(c), p->amount}, {merchant_account(merchant, c), net->neg().value()}};
  if (!fee->is_zero()) postings.push_back({fees_account(c), fee->neg().value()});
  if (auto e = ledger_.post("capture " + p->id, std::move(postings)); !e) {
    // Can't happen with a validated amount, and the bank has already
    // captured; surface it loudly rather than hide it.
    release(p->id);
    return fail(e.error());
  }
  return finish(p->id, [](Payment& q) { q.status = Status::captured; }, "payment.captured");
}

Result<Payment> PaymentService::void_payment(std::string_view merchant, std::string_view id) {
  auto p = begin(merchant, id, Status::authorized);
  if (!p) return fail(p.error());
  if (auto r = acquirer_.void_authorization(p->acquirer_ref, p->id + "/void"); !r) {
    release(p->id);
    return fail(r.error());
  }
  return finish(p->id, [](Payment& q) { q.status = Status::voided; }, "payment.voided");
}

Result<Payment> PaymentService::refund(std::string_view merchant, std::string_view id, const Amount& amount) {
  if (amount.minor() <= 0) return fail(Errc::invalid_amount, "refund must be positive");
  auto p = begin(merchant, id, Status::captured);
  if (!p) return fail(p.error());
  auto after = p->refunded.add(amount);
  if (!after || after->minor() > p->amount.minor()) {
    release(p->id);
    return fail(after ? Error{Errc::invalid_amount, "refund exceeds the captured amount"} : after.error());
  }

  // Take the money from the merchant's balance first: if they can't cover
  // it, the bank is never asked. If the bank then fails, put it back. A
  // two-step saga in miniature.
  const auto& c = amount.currency();
  const auto merchant_acct = merchant_account(merchant, c);
  if (auto e = ledger_.post("refund " + p->id, {{merchant_acct, amount}, {receivable_account(c), amount.neg().value()}}); !e) {
    release(p->id);
    return fail(e.error());
  }
  const auto key = p->id + "/refund/" + std::to_string(next_refund_++);
  if (auto r = acquirer_.refund(p->acquirer_ref, amount, key); !r) {
    (void)ledger_.post("refund reversed " + p->id, {{receivable_account(c), amount}, {merchant_acct, amount.neg().value()}});
    release(p->id);
    return fail(r.error());
  }
  const auto total = *after;
  return finish(p->id,
                [&](Payment& q) {
                  q.refunded = total;
                  if (q.refunded == q.amount) q.status = Status::refunded;
                },
                "payment.refunded");
}

}  // namespace payd
