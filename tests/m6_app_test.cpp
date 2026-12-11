// Milestone 6: the whole service over real sockets, webhooks included.
#include <gtest/gtest.h>
#include <httplib.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <mutex>
#include <thread>

#include "payd/app.hpp"
#include "payd/http_server.hpp"

using namespace payd;
using nlohmann::json;

namespace {

// A merchant's webhook endpoint: records what arrives.
struct Receiver {
  httplib::Server server;
  std::thread thread;
  int port = 0;
  std::mutex mu;
  std::vector<std::pair<std::string, std::string>> got;  // signature header, body

  Receiver() {
    server.Post("/hooks", [this](const httplib::Request& req, httplib::Response& res) {
      std::lock_guard lock(mu);
      got.emplace_back(req.get_header_value("payd-signature"), req.body);
      res.status = 200;
    });
    port = server.bind_to_any_port("127.0.0.1");
    thread = std::thread([this] { server.listen_after_bind(); });
    server.wait_until_ready();
  }
  ~Receiver() {
    server.stop();
    thread.join();
  }
  std::size_t count() {
    std::lock_guard lock(mu);
    return got.size();
  }
};

bool eventually(const std::function<bool()>& cond) {
  for (int i = 0; i < 100; ++i) {
    if (cond()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  return cond();
}

}  // namespace

TEST(App, ServesTheApiAndDeliversSignedWebhooks) {
  Receiver hooks;
  AppConfig cfg;
  cfg.port = 0;
  cfg.dev_api_key = "sk_test_e2e";
  cfg.dev_webhook_url = "http://127.0.0.1:" + std::to_string(hooks.port) + "/hooks";
  cfg.dev_webhook_secret = "whsec_e2e";
  cfg.worker_interval = std::chrono::milliseconds(20);
  App app(cfg);
  auto port = app.start();
  ASSERT_TRUE(port) << port.error().message;

  httplib::Client client("127.0.0.1", *port);
  auto health = client.Get("/healthz");
  ASSERT_TRUE(health);
  EXPECT_EQ(health->status, 200);
  EXPECT_EQ(client.Get("/v1/balance?currency=USD")->status, 401);

  httplib::Headers auth{{"Authorization", "Bearer sk_test_e2e"}, {"Idempotency-Key", "e2e-1"}};
  auto created = client.Post("/v1/payments", auth, R"({"amount":"25.00","currency":"USD"})", "application/json");
  ASSERT_TRUE(created);
  ASSERT_EQ(created->status, 201) << created->body;
  const std::string id = json::parse(created->body)["id"];
  EXPECT_FALSE(created->get_header_value("x-request-id").empty());

  auto replay = client.Post("/v1/payments", auth, R"({"amount":"25.00","currency":"USD"})", "application/json");
  EXPECT_EQ(replay->get_header_value("idempotent-replayed"), "true");

  httplib::Headers key_only{{"Authorization", "Bearer sk_test_e2e"}};
  auto captured = client.Post("/v1/payments/" + id + "/capture", key_only, "", "application/json");
  ASSERT_EQ(captured->status, 200) << captured->body;

  ASSERT_TRUE(eventually([&] { return hooks.count() >= 2; })) << "the worker relays and delivers both events";
  std::lock_guard lock(hooks.mu);
  for (const auto& [signature, body] : hooks.got) {
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(
                         std::chrono::system_clock::now().time_since_epoch()).count();
    EXPECT_TRUE(verify(signature, "whsec_e2e", body, now, 300)) << body;
  }
  EXPECT_EQ(json::parse(hooks.got[0].second)["type"], "payment.authorized");
  EXPECT_EQ(json::parse(hooks.got[1].second)["type"], "payment.captured");
}

TEST(App, ShutdownIsOrderedAndFlushesTheOutbox) {
  Receiver hooks;
  AppConfig cfg;
  cfg.port = 0;
  cfg.dev_api_key = "sk_test_e2e";
  cfg.dev_webhook_url = "http://127.0.0.1:" + std::to_string(hooks.port) + "/hooks";
  cfg.worker_interval = std::chrono::hours(1);  // the worker won't run again on its own
  App app(cfg);
  auto port = app.start();
  ASSERT_TRUE(port);

  httplib::Client client("127.0.0.1", *port);
  httplib::Headers auth{{"Authorization", "Bearer sk_test_e2e"}};
  ASSERT_EQ(client.Post("/v1/payments", auth, R"({"amount":"1.00","currency":"USD"})", "application/json")->status, 201);

  app.shutdown();
  app.shutdown();  // twice is fine
  EXPECT_EQ(app.shutdown_steps(), (std::vector<std::string>{"http_stopped", "worker_stopped", "outbox_flushed"}));
  EXPECT_EQ(hooks.count(), 1u) << "the event committed before shutdown was delivered by the final flush";
  EXPECT_FALSE(client.Get("/healthz")) << "no longer accepting connections";
}

TEST(HttpAdapter, LowercasesHeadersAndCopiesQuery) {
  httplib::Request req;
  req.method = "GET";
  req.path = "/v1/balance";
  req.headers.emplace("Authorization", "Bearer x");
  req.params.emplace("currency", "USD");
  auto r = to_request(req);
  EXPECT_EQ(r.header("authorization"), "Bearer x");
  EXPECT_EQ(r.query["currency"], "USD");
}
