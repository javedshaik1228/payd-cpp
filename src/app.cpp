#include "payd/app.hpp"

#include "payd/http_server.hpp"

namespace payd {

namespace {

// In-process stand-ins for the bank and the risk service, so the binary
// runs on its own. The Go version has cmd/sim with gRPC simulators.
class SimAcquirer : public Acquirer {
 public:
  Result<std::string> authorize(const Payment& p, std::string_view) override { return "sim_" + p.id; }
  Result<void> capture(std::string_view, const Amount&, std::string_view) override { return {}; }
  Result<void> refund(std::string_view, const Amount&, std::string_view) override { return {}; }
  Result<void> void_authorization(std::string_view, std::string_view) override { return {}; }
};

class SimRisk : public RiskEngine {
 public:
  // Large payments look risky: over 10,000 in major units scores 90.
  Result<int> score(const Payment& p) override {
    std::int64_t major = p.amount.minor();
    for (int i = 0; i < p.amount.currency().minor_units(); ++i) major /= 10;
    return major > 10000 ? 90 : 10;
  }
};

}  // namespace

App::App(AppConfig cfg) : cfg_(std::move(cfg)) {
  acquirer_ = std::make_unique<SimAcquirer>();
  risk_ = std::make_unique<SimRisk>();
  payments_ = std::make_unique<PaymentService>(ledger_, merchants_, *acquirer_, *risk_, outbox_);
  limiter_ = std::make_unique<RateLimiter>(cfg_.rate, cfg_.burst);
  api_ = std::make_unique<Api>(*payments_, merchants_, ledger_, *limiter_, idempotency_);
  poster_ = std::make_unique<HttplibPoster>();
  dispatcher_ = std::make_unique<Dispatcher>(merchants_, *poster_);
  if (!cfg_.dev_api_key.empty()) {
    (void)merchants_.add({"m42", "Development merchant", Api::hash_api_key(cfg_.dev_api_key), cfg_.dev_webhook_url,
                          cfg_.dev_webhook_secret, 290});
  }
}

App::~App() { shutdown(); }

Result<int> App::start() {
  std::lock_guard lock(mu_);
  if (started_) return fail(Errc::invalid_state, "already started");
  server_ = std::make_unique<httplib::Server>();
  mount(*server_, *api_);
  int port = cfg_.port;
  if (port == 0) {
    port = server_->bind_to_any_port(cfg_.host);
  } else if (!server_->bind_to_port(cfg_.host, port)) {
    port = -1;
  }
  if (port < 0) return fail(Errc::unavailable, "cannot listen on " + cfg_.host + ":" + std::to_string(cfg_.port));
  server_thread_ = std::thread([this] { server_->listen_after_bind(); });
  // A stop() before the listen loop starts would be missed, and shutdown
  // would wait forever: so don't return until it's running.
  server_->wait_until_ready();
  worker_thread_ = std::thread([this] { work(); });
  started_ = true;
  return port;
}

void App::work() {
  std::unique_lock lock(mu_);
  while (!stopping_) {
    lock.unlock();
    const auto now = std::chrono::system_clock::now();
    relay_once(outbox_, *dispatcher_, now);
    dispatcher_->deliver_due(now);
    lock.lock();
    wake_.wait_for(lock, cfg_.worker_interval, [this] { return stopping_; });
  }
}

void App::shutdown() {
  {
    std::lock_guard lock(mu_);
    if (!started_ || stopped_) return;
    stopped_ = true;
  }
  // 1. Stop accepting connections; listen() returns once in-flight
  //    requests have finished.
  server_->stop();
  if (server_thread_.joinable()) server_thread_.join();
  {
    std::lock_guard lock(mu_);
    steps_.push_back("http_stopped");
  }

  // 2. Stop the worker, then flush: every event committed before the HTTP
  //    server stopped gets one delivery attempt now.
  {
    std::lock_guard lock(mu_);
    stopping_ = true;
  }
  wake_.notify_all();
  if (worker_thread_.joinable()) worker_thread_.join();
  const auto now = std::chrono::system_clock::now();
  relay_once(outbox_, *dispatcher_, now);
  dispatcher_->deliver_due(now);
  std::lock_guard lock(mu_);
  steps_.push_back("worker_stopped");
  steps_.push_back("outbox_flushed");
}

std::vector<std::string> App::shutdown_steps() const {
  std::lock_guard lock(mu_);
  return steps_;
}

}  // namespace payd
