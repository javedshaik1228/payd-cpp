#include "payd/outbox.hpp"

#include "payd/api.hpp"

namespace payd {

void Outbox::publish(const Event& e) {
  std::lock_guard lock(mu_);
  const auto seq = next_seq_++;
  nlohmann::json payload{{"id", "evt_" + std::to_string(seq)}, {"type", e.type}, {"data", payment_json(e.payment)}};
  queue_.push_back(OutboxMessage{seq, e.type, e.payment.merchant, payload.dump()});
}

std::size_t Outbox::drain(std::size_t limit, const std::function<bool(const OutboxMessage&)>& deliver) {
  // Copy the batch out and deliver without the lock: deliver may be slow,
  // and publishers must not wait for it.
  std::deque<OutboxMessage> batch;
  {
    std::lock_guard lock(mu_);
    for (std::size_t i = 0; i < limit && i < queue_.size(); ++i) batch.push_back(queue_[i]);
  }
  std::size_t taken = 0;
  for (const auto& m : batch) {
    if (!deliver(m)) break;
    ++taken;
  }
  // Only one relay drains (milestone 6 runs one), so the front of the queue
  // is still the batch we took.
  std::lock_guard lock(mu_);
  for (std::size_t i = 0; i < taken; ++i) queue_.pop_front();
  return taken;
}

std::size_t Outbox::pending() const {
  std::lock_guard lock(mu_);
  return queue_.size();
}

}  // namespace payd
