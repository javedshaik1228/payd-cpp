#pragma once
// A per-key token bucket, stored as GCRA's one timestamp per key, in
// integer nanoseconds. The Go version is internal/ratelimit; an earlier
// floating-point bucket there drifted and refused requests it should have
// allowed.

#include <chrono>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>

namespace payd {

class RateLimiter {
 public:
  using Clock = std::function<std::chrono::steady_clock::time_point()>;

  struct Decision {
    bool allowed;
    std::chrono::nanoseconds retry_after;  // zero when allowed
  };

  // rate requests per second sustained, burst at once. The clock is
  // injectable so tests can move time by hand.
  RateLimiter(double rate, int burst, Clock clock = [] { return std::chrono::steady_clock::now(); });

  Decision allow(std::string_view key);

 private:
  std::chrono::nanoseconds interval_;  // time to earn one token
  std::chrono::nanoseconds window_;    // interval * burst
  Clock clock_;
  std::mutex mu_;
  std::map<std::string, std::chrono::steady_clock::time_point, std::less<>> tat_;  // theoretical arrival time
};

}  // namespace payd
