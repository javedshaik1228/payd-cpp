#include "payd/idempotency.hpp"

namespace payd {

IdempotencyStore::Begin IdempotencyStore::begin(std::string_view key, std::string_view fingerprint) {
  std::lock_guard lock(mu_);
  auto it = records_.find(key);
  if (it == records_.end()) {
    records_.emplace(std::string(key), Record{std::string(fingerprint), false, {}});
    return {Outcome::started, {}};
  }
  if (it->second.fingerprint != fingerprint) return {Outcome::mismatch, {}};
  if (!it->second.done) return {Outcome::in_flight, {}};
  return {Outcome::replay, it->second.response};
}

void IdempotencyStore::complete(std::string_view key, const HttpResponse& response) {
  std::lock_guard lock(mu_);
  if (auto it = records_.find(key); it != records_.end()) {
    it->second.done = true;
    it->second.response = response;
  }
}

void IdempotencyStore::abandon(std::string_view key) {
  std::lock_guard lock(mu_);
  if (auto it = records_.find(key); it != records_.end()) records_.erase(it);
}

}  // namespace payd
