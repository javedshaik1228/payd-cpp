#pragma once
// Payments: authorize, capture, void and refund, with the bank behind an
// interface and every movement of money in the ledger. The Go version is
// internal/payment.

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>

#include "payd/ledger.hpp"
#include "payd/merchant.hpp"

namespace payd {

enum class Status { pending, authorized, captured, refunded, voided, declined, failed };
std::string_view to_string(Status s) noexcept;

// can_transition is the state machine:
//   pending    -> authorized | declined | failed
//   authorized -> captured | voided
//   captured   -> refunded (once fully refunded; partial refunds stay captured)
bool can_transition(Status from, Status to) noexcept;

struct Payment {
  std::string id;
  std::string merchant;
  Amount amount;
  Amount refunded;
  Status status = Status::pending;
  std::string acquirer_ref;
  std::string reason;          // why it was declined or failed
  std::uint64_t version = 0;   // bumped on every change
  bool busy = false;           // a call to the bank is in flight
};

struct Event {
  std::string type;  // payment.authorized, payment.captured, ...
  Payment payment;   // the payment as it was right after the change
};

// The ports: the service depends on these interfaces, and tests (or the
// real bank client) plug in implementations. In Go these are small
// interfaces satisfied implicitly; in C++ they're abstract classes.
class Acquirer {
 public:
  virtual ~Acquirer() = default;
  // authorize returns the bank's reference, or an error. Errc::declined
  // means the bank said no; anything else means it couldn't answer.
  virtual Result<std::string> authorize(const Payment& p, std::string_view idempotency_key) = 0;
  virtual Result<void> capture(std::string_view ref, const Amount& amount, std::string_view idempotency_key) = 0;
  virtual Result<void> refund(std::string_view ref, const Amount& amount, std::string_view idempotency_key) = 0;
  virtual Result<void> void_authorization(std::string_view ref, std::string_view idempotency_key) = 0;
};

class RiskEngine {
 public:
  virtual ~RiskEngine() = default;
  virtual Result<int> score(const Payment& p) = 0;  // 0 (safe) .. 100
};

class EventSink {
 public:
  virtual ~EventSink() = default;
  virtual void publish(const Event& e) = 0;
};

struct ServiceConfig {
  int decline_at = 80;  // risk scores at or above this decline
};

// PaymentService is safe for concurrent use. It never holds its lock while
// calling the bank: a payment being worked on is marked busy instead, and a
// second operation on it gets Errc::conflict.
class PaymentService {
 public:
  PaymentService(Ledger& ledger, MerchantDirectory& merchants, Acquirer& acquirer, RiskEngine& risk,
                 EventSink& events, ServiceConfig cfg = {});

  // create authorizes a payment. A retry with the same idempotency key
  // returns the same payment; the same key with another amount is
  // Errc::idempotency_mismatch. A declined or failed payment is returned
  // as a payment with that status, not as an error.
  Result<Payment> create(std::string_view merchant, const Amount& amount, std::string_view idempotency_key);
  Result<Payment> get(std::string_view merchant, std::string_view id) const;
  Result<Payment> capture(std::string_view merchant, std::string_view id);
  Result<Payment> void_payment(std::string_view merchant, std::string_view id);
  Result<Payment> refund(std::string_view merchant, std::string_view id, const Amount& amount);

  // Ledger account names for a merchant's money.
  static std::string merchant_account(std::string_view merchant, const Currency& c);
  static std::string receivable_account(const Currency& c);
  static std::string fees_account(const Currency& c);

 private:
  Result<Payment> begin(std::string_view merchant, std::string_view id, Status want);
  Payment finish(const std::string& id, const std::function<void(Payment&)>& change, const char* event);
  void release(const std::string& id);
  void ensure_accounts(std::string_view merchant, const Currency& c);

  Ledger& ledger_;
  MerchantDirectory& merchants_;
  Acquirer& acquirer_;
  RiskEngine& risk_;
  EventSink& events_;
  ServiceConfig cfg_;

  mutable std::mutex mu_;
  std::map<std::string, Payment, std::less<>> payments_;
  std::map<std::string, std::string, std::less<>> by_key_;  // merchant + '\n' + key -> payment id
  std::atomic<std::uint64_t> next_id_{1};
  std::atomic<std::uint64_t> next_refund_{1};
};

}  // namespace payd
