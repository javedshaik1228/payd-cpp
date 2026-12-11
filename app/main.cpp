// payd: the payments service. Configuration comes from the environment:
//
//   PAYD_ADDR              listen address, default 127.0.0.1:8080
//   PAYD_DEV_API_KEY       the development merchant m42's key, default sk_test_dev_m42
//   PAYD_DEV_WEBHOOK_URL   where m42's webhooks go (http:// only), default none
//
// Stop it with Ctrl+C or SIGTERM: it stops accepting requests, finishes
// the ones in flight, delivers pending webhooks once, and exits.
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <string>
#include <thread>

#include "payd/app.hpp"

namespace {

// A signal handler may only touch a volatile sig_atomic_t (or a lock-free
// atomic). Go's signal.NotifyContext delivers signals on a channel instead,
// which is why its shutdown code reads so much more simply.
volatile std::sig_atomic_t g_stop = 0;

extern "C" void on_signal(int) { g_stop = 1; }

std::string env(const char* name, std::string fallback) {
  const char* v = std::getenv(name);
  return v && *v ? std::string(v) : fallback;
}

}  // namespace

int main() {
  payd::AppConfig cfg;
  const auto addr = env("PAYD_ADDR", "127.0.0.1:8080");
  const auto colon = addr.rfind(':');
  if (colon == std::string::npos) {
    std::cerr << "PAYD_ADDR must be host:port\n";
    return 2;
  }
  cfg.host = addr.substr(0, colon);
  try {
    cfg.port = std::stoi(addr.substr(colon + 1));
  } catch (const std::exception&) {
    std::cerr << "PAYD_ADDR has a bad port\n";
    return 2;
  }
  cfg.dev_api_key = env("PAYD_DEV_API_KEY", "sk_test_dev_m42");
  cfg.dev_webhook_url = env("PAYD_DEV_WEBHOOK_URL", "");

  std::signal(SIGINT, on_signal);
  std::signal(SIGTERM, on_signal);

  payd::App app(cfg);
  auto port = app.start();
  if (!port) {
    std::cerr << "payd: " << port.error().message << "\n";
    return 1;
  }
  std::cout << "payd listening on " << cfg.host << ":" << *port << std::endl;

  while (!g_stop) std::this_thread::sleep_for(std::chrono::milliseconds(100));

  std::cout << "payd shutting down" << std::endl;
  app.shutdown();
  for (const auto& step : app.shutdown_steps()) std::cout << "  " << step << "\n";
  return 0;
}
