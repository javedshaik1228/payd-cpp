#include "payd/ratelimit.hpp"

#include <stdexcept>

namespace payd {

RateLimiter::RateLimiter(double rate, int burst, Clock clock) : clock_(std::move(clock)) {
  if (rate <= 0 || burst < 1) throw std::invalid_argument("rate must be positive and burst at least 1");
  interval_ = std::chrono::nanoseconds(static_cast<std::int64_t>(1e9 / rate));
  window_ = interval_ * burst;
}

RateLimiter::Decision RateLimiter::allow(std::string_view key) {
  const auto now = clock_();
  std::lock_guard lock(mu_);
  auto it = tat_.find(key);
  auto tat = (it == tat_.end() || it->second < now) ? now : it->second;  // idle: the bucket is full
  const auto next = tat + interval_;
  if (const auto ahead = next - now; ahead > window_) {
    return {false, std::chrono::duration_cast<std::chrono::nanoseconds>(ahead - window_)};
  }
  if (it == tat_.end()) {
    tat_.emplace(std::string(key), next);
  } else {
    it->second = next;
  }
  return {true, std::chrono::nanoseconds::zero()};
}

}  // namespace payd
