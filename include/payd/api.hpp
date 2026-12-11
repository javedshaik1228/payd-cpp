#pragma once
// payd's public HTTP API, on plain request and response structs. The Go
// version is internal/httpapi: the same routes, the same middleware order,
// the same problem+json errors.
//
//   POST /v1/payments                 {"amount": "12.34", "currency": "USD"}
//   GET  /v1/payments/{id}
//   POST /v1/payments/{id}/capture
//   POST /v1/payments/{id}/void
//   POST /v1/payments/{id}/refunds    {"amount": "5.00"}
//   GET  /v1/balance?currency=USD
//   GET  /healthz                     (no authentication)
//
// Every /v1 request needs "Authorization: Bearer <api key>". POSTs accept
// an Idempotency-Key header.

#include <atomic>

#include <nlohmann/json.hpp>

#include "payd/http_types.hpp"
#include "payd/idempotency.hpp"
#include "payd/payment.hpp"
#include "payd/ratelimit.hpp"

namespace payd {

class Api {
 public:
  Api(PaymentService& payments, MerchantDirectory& merchants, Ledger& ledger, RateLimiter& limiter,
      IdempotencyStore& idempotency);

  // handle runs the middleware chain and the route. It never throws: an
  // unexpected exception becomes a 500, like Go's Recover middleware.
  HttpResponse handle(const HttpRequest& req);

  // hash_api_key is what MerchantDirectory stores: hex SHA-256 of the key.
  static std::string hash_api_key(std::string_view key);

 private:
  HttpResponse route(const HttpRequest& req, const Merchant& m);

  PaymentService& payments_;
  MerchantDirectory& merchants_;
  Ledger& ledger_;
  RateLimiter& limiter_;
  IdempotencyStore& idempotency_;
  std::atomic<std::uint64_t> next_request_{1};
};

// problem builds an RFC 9457 problem+json response.
HttpResponse problem(int status, std::string_view slug, std::string_view title, std::string_view detail = {});
// status_for maps an error code to its HTTP status.
int status_for(Errc c) noexcept;
// payment_json is a payment as the API and webhooks show it.
nlohmann::json payment_json(const Payment& p);

}  // namespace payd
