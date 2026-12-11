#pragma once
// The transactional outbox: events are written alongside the change that
// caused them and published later by a relay, so an event is never lost
// and never announces a change that didn't happen. The Go version is
// internal/outbox, backed by a Postgres table written in the same
// transaction as the payment; here the store is in memory.

#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>

#include "payd/payment.hpp"

namespace payd {

struct OutboxMessage {
  std::uint64_t seq = 0;
  std::string type;      // payment.captured, ...
  std::string merchant;  // the partition key: one merchant's events stay in order
  std::string payload;   // {"id": "evt_...", "type": ..., "data": {payment}}
};

// Outbox is the payment service's EventSink. Safe for concurrent use.
class Outbox : public EventSink {
 public:
  void publish(const Event& e) override;

  // drain hands up to limit pending messages to deliver, oldest first, and
  // removes each one deliver accepts. It stops at the first refusal, so
  // order is kept: a message is never skipped. Returns how many were taken.
  std::size_t drain(std::size_t limit, const std::function<bool(const OutboxMessage&)>& deliver);
  std::size_t pending() const;

 private:
  mutable std::mutex mu_;
  std::deque<OutboxMessage> queue_;
  std::uint64_t next_seq_ = 1;
};

}  // namespace payd
