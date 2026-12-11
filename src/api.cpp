#include "payd/api.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <vector>

#include "payd/sha256.hpp"

namespace payd {

using nlohmann::json;

namespace {

std::vector<std::string_view> split_path(std::string_view path) {
  std::vector<std::string_view> parts;
  while (!path.empty()) {
    if (path.front() == '/') {
      path.remove_prefix(1);
      continue;
    }
    const auto slash = path.find('/');
    parts.push_back(path.substr(0, slash));
    if (slash == std::string_view::npos) break;
    path.remove_prefix(slash);
  }
  return parts;
}

HttpResponse json_response(int status, const json& body) {
  HttpResponse r;
  r.status = status;
  r.headers["content-type"] = "application/json";
  r.body = body.dump();
  return r;
}

HttpResponse from_error(const Error& e) {
  const auto code = to_string(e.code);
  return problem(status_for(e.code), code, code, e.message);
}

// parse_body decodes a JSON object strictly: only the listed string fields,
// each present. Unknown fields are an error, as DisallowUnknownFields makes
// them in Go: a typo'd field silently ignored is a bug report later.
Result<std::map<std::string, std::string>> parse_body(std::string_view body, std::initializer_list<const char*> fields) {
  if (body.size() > 64 * 1024) return fail(Errc::bad_request, "body too large");
  json j = json::parse(body, nullptr, /*allow_exceptions=*/false);
  if (j.is_discarded() || !j.is_object()) return fail(Errc::bad_request, "body must be a JSON object");
  std::map<std::string, std::string> out;
  for (const char* f : fields) {
    auto it = j.find(f);
    if (it == j.end() || !it->is_string()) return fail(Errc::bad_request, std::string("\"") + f + "\" must be a string");
    out[f] = it->get<std::string>();
  }
  for (const auto& item : j.items()) {
    if (!out.contains(item.key())) return fail(Errc::bad_request, "unknown field \"" + item.key() + "\"");
  }
  return out;
}

}  // namespace

json payment_json(const Payment& p) {
  json j{{"id", p.id},
         {"merchant", p.merchant},
         {"amount", p.amount.format()},
         {"currency", std::string(p.amount.currency().code())},
         {"refunded", p.refunded.format()},
         {"status", std::string(to_string(p.status))}};
  if (!p.reason.empty()) j["reason"] = p.reason;
  return j;
}

int status_for(Errc c) noexcept {
  switch (c) {
    case Errc::bad_request: return 400;
    case Errc::unauthorized: return 401;
    case Errc::declined: return 402;
    case Errc::not_found: return 404;
    case Errc::duplicate:
    case Errc::conflict:
    case Errc::invalid_state: return 409;
    case Errc::invalid_amount:
    case Errc::unknown_currency:
    case Errc::currency_mismatch:
    case Errc::overflow:
    case Errc::insufficient_funds:
    case Errc::idempotency_mismatch: return 422;
    case Errc::rate_limited: return 429;
    case Errc::unavailable: return 503;
    case Errc::unbalanced: return 500;
  }
  return 500;
}

HttpResponse problem(int status, std::string_view slug, std::string_view title, std::string_view detail) {
  json body{{"type", "https://payd.example/problems/" + std::string(slug)},
            {"title", std::string(title)},
            {"status", status}};
  if (!detail.empty()) body["detail"] = std::string(detail);
  HttpResponse r;
  r.status = status;
  r.headers["content-type"] = "application/problem+json";
  r.body = body.dump();
  return r;
}

std::string Api::hash_api_key(std::string_view key) { return to_hex(sha256(key)); }

Api::Api(PaymentService& payments, MerchantDirectory& merchants, Ledger& ledger, RateLimiter& limiter,
         IdempotencyStore& idempotency)
    : payments_(payments), merchants_(merchants), ledger_(ledger), limiter_(limiter), idempotency_(idempotency) {}

HttpResponse Api::handle(const HttpRequest& req) {
  // Request ID: echo the caller's, or make one, so logs on both sides join up.
  std::string request_id(req.header("x-request-id"));
  if (request_id.empty()) request_id = "req_" + std::to_string(next_request_++);

  HttpResponse resp;
  try {
    if (req.method == "GET" && req.path == "/healthz") {
      resp.body = "ok\n";
      resp.headers["content-type"] = "text/plain";
    } else {
      // Authenticate: the merchant comes from the API key, never from the body.
      const auto auth = req.header("authorization");
      constexpr std::string_view kBearer = "Bearer ";
      auto m = auth.starts_with(kBearer) ? merchants_.by_key_hash(hash_api_key(auth.substr(kBearer.size())))
                                         : Result<Merchant>(fail(Errc::unauthorized, "missing bearer token"));
      if (!m) {
        resp = problem(401, "unauthorized", "Unauthorized", "a valid API key is required");
        resp.headers["www-authenticate"] = "Bearer";
      } else if (auto d = limiter_.allow(m->id); !d.allowed) {
        const auto secs = std::chrono::duration<double>(d.retry_after).count();
        resp = problem(429, "rate_limited", "Too many requests");
        resp.headers["retry-after"] = std::to_string(static_cast<long long>(std::ceil(secs)));
      } else if (const auto key = req.header("idempotency-key"); req.method == "POST" && !key.empty()) {
        // Scope keys per merchant, and fingerprint the request so a key
        // reused for a different request is caught.
        const auto scoped = m->id + "\n" + std::string(key);
        const auto fingerprint = to_hex(sha256(req.method + " " + req.path + "\n" + req.body));
        auto b = idempotency_.begin(scoped, fingerprint);
        switch (b.outcome) {
          case IdempotencyStore::Outcome::replay:
            resp = b.response;
            resp.headers["idempotent-replayed"] = "true";
            break;
          case IdempotencyStore::Outcome::in_flight:
            resp = problem(409, "idempotency_in_flight", "A request with this key is in progress");
            break;
          case IdempotencyStore::Outcome::mismatch:
            resp = problem(422, "idempotency_mismatch", "Idempotency key reused with a different request");
            break;
          case IdempotencyStore::Outcome::started:
            resp = route(req, *m);
            // Store everything but server errors: those are worth retrying.
            if (resp.status >= 500) {
              idempotency_.abandon(scoped);
            } else {
              idempotency_.complete(scoped, resp);
            }
            break;
        }
      } else {
        resp = route(req, *m);
      }
    }
  } catch (...) {
    // Recover: a bug in one handler is a 500 for one request, not a crash.
    resp = problem(500, "internal", "Internal error");
  }
  resp.headers["x-request-id"] = request_id;
  return resp;
}

HttpResponse Api::route(const HttpRequest& req, const Merchant& m) {
  const auto parts = split_path(req.path);
  const auto n = parts.size();
  if (n < 2 || parts[0] != "v1") return problem(404, "not_found", "Not found");

  if (parts[1] == "balance" && n == 2) {
    if (req.method != "GET") return problem(405, "method_not_allowed", "Method not allowed");
    auto q = req.query.find("currency");
    auto c = Currency::from_code(q == req.query.end() ? "" : q->second);
    if (!c) return from_error(c.error());
    auto b = ledger_.balance(PaymentService::merchant_account(m.id, *c));
    const auto available = b ? b->format() : Amount::zero(*c).format();
    return json_response(200, json{{"currency", std::string(c->code())}, {"available", available}});
  }

  if (parts[1] != "payments") return problem(404, "not_found", "Not found");

  if (n == 2) {
    if (req.method != "POST") return problem(405, "method_not_allowed", "Method not allowed");
    auto body = parse_body(req.body, {"amount", "currency"});
    if (!body) return from_error(body.error());
    auto c = Currency::from_code(body->at("currency"));
    if (!c) return from_error(c.error());
    auto amount = Amount::parse(body->at("amount"), *c);
    if (!amount) return from_error(amount.error());
    auto p = payments_.create(m.id, *amount, req.header("idempotency-key"));
    if (!p) return from_error(p.error());
    return json_response(201, payment_json(*p));
  }

  const auto id = parts[2];
  if (n == 3) {
    if (req.method != "GET") return problem(405, "method_not_allowed", "Method not allowed");
    auto p = payments_.get(m.id, id);
    return p ? json_response(200, payment_json(*p)) : from_error(p.error());
  }
  if (n == 4 && req.method == "POST") {
    Result<Payment> p = fail(Errc::not_found, "no such route");
    if (parts[3] == "capture") {
      p = payments_.capture(m.id, id);
    } else if (parts[3] == "void") {
      p = payments_.void_payment(m.id, id);
    } else if (parts[3] == "refunds") {
      auto body = parse_body(req.body, {"amount"});
      if (!body) return from_error(body.error());
      auto current = payments_.get(m.id, id);
      if (!current) return from_error(current.error());
      auto amount = Amount::parse(body->at("amount"), current->amount.currency());
      if (!amount) return from_error(amount.error());
      p = payments_.refund(m.id, id, *amount);
    } else {
      return problem(404, "not_found", "Not found");
    }
    return p ? json_response(200, payment_json(*p)) : from_error(p.error());
  }
  return problem(404, "not_found", "Not found");
}

}  // namespace payd
