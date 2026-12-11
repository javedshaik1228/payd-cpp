#pragma once
// The service: every component wired together, an HTTP server, a worker
// that relays the outbox and delivers webhooks, and an ordered shutdown.
// The Go version is cmd/payd plus internal/app.

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "payd/api.hpp"
#include "payd/webhook.hpp"

namespace httplib {
class Server;
}

namespace payd {

struct AppConfig {
  std::string host = "127.0.0.1";
  int port = 8080;  // 0 picks a free port
  double rate = 50;  // requests per second per merchant
  int burst = 100;
  std::chrono::milliseconds worker_interval{100};
  // A development merchant, m42, so the service is usable at once.
  std::string dev_api_key = "sk_test_dev_m42";
  std::string dev_webhook_url;
  std::string dev_webhook_secret = "whsec_dev";
};

class App {
 public:
  explicit App(AppConfig cfg);
  ~App();
  App(const App&) = delete;
  App& operator=(const App&) = delete;

  // start binds the listener and starts the server and worker threads. It
  // returns the bound port.
  Result<int> start();

  // shutdown stops in order: stop accepting and finish in-flight requests,
  // relay and deliver what's left once, then stop the worker. Safe to call
  // twice; the destructor calls it.
  void shutdown();

  std::vector<std::string> shutdown_steps() const;
  Api& api() { return *api_; }

 private:
  void work();

  AppConfig cfg_;
  // Components, in dependency order: members are destroyed in reverse.
  Ledger ledger_;
  MerchantDirectory merchants_;
  std::unique_ptr<Acquirer> acquirer_;
  std::unique_ptr<RiskEngine> risk_;
  Outbox outbox_;
  std::unique_ptr<PaymentService> payments_;
  std::unique_ptr<RateLimiter> limiter_;
  IdempotencyStore idempotency_;
  std::unique_ptr<Api> api_;
  std::unique_ptr<HttpPoster> poster_;
  std::unique_ptr<Dispatcher> dispatcher_;
  std::unique_ptr<httplib::Server> server_;

  std::thread server_thread_;
  std::thread worker_thread_;
  mutable std::mutex mu_;
  std::condition_variable wake_;
  bool stopping_ = false;
  bool started_ = false;
  bool stopped_ = false;
  std::vector<std::string> steps_;
};

}  // namespace payd
