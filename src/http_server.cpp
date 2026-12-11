#include "payd/http_server.hpp"

#include <algorithm>
#include <cctype>

namespace payd {

namespace {

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

}  // namespace

HttpRequest to_request(const httplib::Request& req) {
  HttpRequest r;
  r.method = req.method;
  r.path = req.path;
  for (const auto& [k, v] : req.params) r.query[k] = v;
  for (const auto& [k, v] : req.headers) r.headers[lower(k)] = v;
  r.body = req.body;
  return r;
}

void mount(httplib::Server& server, Api& api) {
  server.set_read_timeout(5, 0);
  server.set_write_timeout(10, 0);
  server.set_keep_alive_timeout(5);
  server.set_payload_max_length(64 * 1024);

  auto handler = [&api](const httplib::Request& req, httplib::Response& res) {
    auto out = api.handle(to_request(req));
    res.status = out.status;
    std::string content_type = "text/plain";
    for (const auto& [k, v] : out.headers) {
      if (k == "content-type") {
        content_type = v;
      } else {
        res.set_header(k, v);
      }
    }
    res.set_content(out.body, content_type);
  };
  server.Get(".*", handler);
  server.Post(".*", handler);
  server.Put(".*", handler);
  server.Delete(".*", handler);
  server.Patch(".*", handler);
}

Result<int> HttplibPoster::post(const std::string& url, const std::string& body,
                                const std::map<std::string, std::string>& headers) {
  // Split "http://host:port/path" into the client's base and the path.
  constexpr std::string_view kScheme = "http://";
  if (!url.starts_with(kScheme)) return fail(Errc::bad_request, "only http:// webhook URLs are supported: " + url);
  const auto slash = url.find('/', kScheme.size());
  const auto base = url.substr(0, slash);
  const auto path = slash == std::string::npos ? std::string("/") : url.substr(slash);

  httplib::Client client(base);
  client.set_connection_timeout(2, 0);
  client.set_read_timeout(5, 0);  // a slow merchant must not hold a worker
  client.set_write_timeout(5, 0);
  httplib::Headers h;
  std::string content_type = "application/json";
  for (const auto& [k, v] : headers) {
    if (k == "content-type") {
      content_type = v;
    } else {
      h.emplace(k, v);
    }
  }
  auto res = client.Post(path, h, body, content_type);
  if (!res) return fail(Errc::unavailable, "webhook POST failed: " + httplib::to_string(res.error()));
  return res->status;
}

}  // namespace payd
