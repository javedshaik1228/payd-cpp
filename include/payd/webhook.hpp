#pragma once
// Webhooks: signed deliveries to merchants, retried with exponential
// backoff and full jitter, then dead-lettered. The Go version is
// internal/webhook.
//
// The dispatcher has no threads of its own: deliver_due(now) does one pass,
// and milestone 6 calls it from a loop. Tests drive it with any `now` they
// like, which is how the Go version's DrainOnce is tested too.

#include <chrono>
#include <cstdint>
#include <map>
#include <mutex>
#include <random>
#include <string>
#include <vector>

#include "payd/merchant.hpp"
#include "payd/outbox.hpp"

namespace payd {

using SysTime = std::chrono::system_clock::time_point;

// sign returns the Payd-Signature header value: "t=<unix>,v1=<hex HMAC of
// "<unix>.<body>">". Signing the timestamp lets receivers reject replays.
std::string sign(std::string_view secret, std::int64_t unix_seconds, std::string_view body);

// verify checks a Payd-Signature header the way a merchant should: parse
// it, recompute the HMAC, compare in constant time, and refuse timestamps
// more than tolerance away from now.
Result<void> verify(std::string_view header, std::string_view secret, std::string_view body, std::int64_t now_unix,
                    std::int64_t tolerance_seconds);

// HttpPoster sends one delivery and returns the HTTP status, or an error
// if there was no response at all.
class HttpPoster {
 public:
  virtual ~HttpPoster() = default;
  virtual Result<int> post(const std::string& url, const std::string& body,
                           const std::map<std::string, std::string>& headers) = 0;
};

struct Delivery {
  std::uint64_t id = 0;
  std::string merchant;
  std::string url;
  std::string event_type;
  std::string body;
  int attempts = 0;
  SysTime next_attempt{};
  std::string last_error;
};

struct DispatcherConfig {
  int max_attempts = 8;
  std::chrono::milliseconds base_backoff{500};
  std::chrono::milliseconds max_backoff{std::chrono::minutes(10)};
  std::uint64_t seed = 1;  // for the jitter; fixed so runs are reproducible
};

class Dispatcher {
 public:
  Dispatcher(MerchantDirectory& merchants, HttpPoster& poster, DispatcherConfig cfg = {});

  // enqueue turns an outbox message into a delivery for its merchant, due
  // now. Merchants without a webhook URL get nothing.
  void enqueue(const OutboxMessage& m, SysTime now);
  // deliver_due attempts every delivery due at or before now, and returns
  // how many it attempted.
  std::size_t deliver_due(SysTime now);

  std::size_t queued() const;
  std::size_t delivered() const;
  std::vector<Delivery> dead_letters() const;
  // backoff is the wait before attempt n+1 after n failures: random in
  // [0, min(max, base * 2^(n-1))].
  std::chrono::milliseconds backoff(int failures);

 private:
  MerchantDirectory& merchants_;
  HttpPoster& poster_;
  DispatcherConfig cfg_;
  mutable std::mutex mu_;
  std::vector<Delivery> queue_;
  std::vector<Delivery> dead_;
  std::size_t delivered_ = 0;
  std::uint64_t next_id_ = 1;
  std::mt19937_64 rng_;
};

// relay_once moves everything pending in the outbox to the dispatcher.
std::size_t relay_once(Outbox& outbox, Dispatcher& dispatcher, SysTime now);

}  // namespace payd
