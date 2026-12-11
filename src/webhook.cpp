#include "payd/webhook.hpp"

#include <algorithm>
#include <charconv>
#include <iterator>

#include "payd/sha256.hpp"

namespace payd {

std::string sign(std::string_view secret, std::int64_t unix_seconds, std::string_view body) {
  const auto t = std::to_string(unix_seconds);
  const auto mac = to_hex(hmac_sha256(secret, t + "." + std::string(body)));
  return "t=" + t + ",v1=" + mac;
}

Result<void> verify(std::string_view header, std::string_view secret, std::string_view body, std::int64_t now_unix,
                    std::int64_t tolerance_seconds) {
  std::string_view t, v1;
  while (!header.empty()) {
    const auto comma = header.find(',');
    auto part = header.substr(0, comma);
    if (part.starts_with("t=")) t = part.substr(2);
    if (part.starts_with("v1=")) v1 = part.substr(3);
    if (comma == std::string_view::npos) break;
    header.remove_prefix(comma + 1);
  }
  std::int64_t ts = 0;
  const auto [ptr, ec] = std::from_chars(t.data(), t.data() + t.size(), ts);
  if (t.empty() || v1.empty() || ec != std::errc{} || ptr != t.data() + t.size()) {
    return fail(Errc::unauthorized, "malformed signature header");
  }
  if (now_unix - ts > tolerance_seconds || ts - now_unix > tolerance_seconds) {
    return fail(Errc::unauthorized, "signature timestamp outside tolerance");
  }
  const auto want = to_hex(hmac_sha256(secret, std::string(t) + "." + std::string(body)));
  if (!constant_time_equal(want, v1)) return fail(Errc::unauthorized, "signature mismatch");
  return {};
}

Dispatcher::Dispatcher(MerchantDirectory& merchants, HttpPoster& poster, DispatcherConfig cfg)
    : merchants_(merchants), poster_(poster), cfg_(cfg), rng_(cfg.seed) {}

void Dispatcher::enqueue(const OutboxMessage& m, SysTime now) {
  auto merchant = merchants_.get(m.merchant);
  if (!merchant || merchant->webhook_url.empty()) return;
  std::lock_guard lock(mu_);
  queue_.push_back(Delivery{next_id_++, m.merchant, merchant->webhook_url, m.type, m.payload, 0, now, {}});
}

std::chrono::milliseconds Dispatcher::backoff(int failures) {
  // Exponential, capped, with full jitter: retries from many deliveries
  // spread out instead of arriving together (a thundering herd).
  auto cap = cfg_.base_backoff;
  for (int i = 1; i < failures && cap < cfg_.max_backoff; ++i) cap *= 2;
  cap = std::min(cap, cfg_.max_backoff);
  std::uniform_int_distribution<std::int64_t> dist(0, cap.count());
  return std::chrono::milliseconds(dist(rng_));
}

std::size_t Dispatcher::deliver_due(SysTime now) {
  // Take the due deliveries out under the lock; post them without it.
  std::vector<Delivery> due;
  {
    std::lock_guard lock(mu_);
    auto split = std::stable_partition(queue_.begin(), queue_.end(), [&](const Delivery& d) { return d.next_attempt > now; });
    due.assign(std::make_move_iterator(split), std::make_move_iterator(queue_.end()));
    queue_.erase(split, queue_.end());
  }

  std::vector<Delivery> retry, dead;
  std::size_t ok = 0;
  for (auto& d : due) {
    ++d.attempts;
    auto merchant = merchants_.get(d.merchant);
    const auto secret = merchant ? merchant->webhook_secret : std::string{};
    const auto unix_now = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
    const std::map<std::string, std::string> headers{
        {"content-type", "application/json"},
        {"payd-signature", sign(secret, unix_now, d.body)},
        {"payd-event", d.event_type},
        {"payd-delivery", "dlv_" + std::to_string(d.id)},  // the receiver's idempotency key
    };
    auto status = poster_.post(d.url, d.body, headers);
    if (status && *status >= 200 && *status < 300) {
      ++ok;
      continue;
    }
    d.last_error = status ? "HTTP " + std::to_string(*status) : status.error().message;
    // 410 Gone: the merchant removed the endpoint; retrying won't help.
    const bool permanent = status && *status == 410;
    if (permanent || d.attempts >= cfg_.max_attempts) {
      dead.push_back(std::move(d));
    } else {
      std::lock_guard lock(mu_);  // backoff uses the shared generator
      d.next_attempt = now + backoff(d.attempts);
      retry.push_back(std::move(d));
    }
  }

  std::lock_guard lock(mu_);
  delivered_ += ok;
  for (auto& d : retry) queue_.push_back(std::move(d));
  for (auto& d : dead) dead_.push_back(std::move(d));
  return due.size();
}

std::size_t Dispatcher::queued() const {
  std::lock_guard lock(mu_);
  return queue_.size();
}

std::size_t Dispatcher::delivered() const {
  std::lock_guard lock(mu_);
  return delivered_;
}

std::vector<Delivery> Dispatcher::dead_letters() const {
  std::lock_guard lock(mu_);
  return dead_;
}

std::size_t relay_once(Outbox& outbox, Dispatcher& dispatcher, SysTime now) {
  std::size_t total = 0;
  while (const auto n = outbox.drain(100, [&](const OutboxMessage& m) {
           dispatcher.enqueue(m, now);
           return true;
         })) {
    total += n;
  }
  return total;
}

}  // namespace payd
