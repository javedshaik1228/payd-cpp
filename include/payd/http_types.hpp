#pragma once
// The HTTP request and response the API works with. Keeping the API on
// plain structs, not on an HTTP library's types, means its tests call
// Api::handle directly: no sockets, no threads, no ports. Milestone 6
// adapts cpp-httplib to these. (In Go, net/http's httptest gives the same
// for free.)

#include <map>
#include <string>
#include <string_view>

namespace payd {

struct HttpRequest {
  std::string method;  // "GET", "POST"
  std::string path;    // "/v1/payments/pay_000001"
  std::map<std::string, std::string> query;
  std::map<std::string, std::string> headers;  // names in lower case
  std::string body;

  std::string_view header(std::string_view name) const {
    auto it = headers.find(std::string(name));
    return it == headers.end() ? std::string_view{} : std::string_view(it->second);
  }
};

struct HttpResponse {
  int status = 200;
  std::map<std::string, std::string> headers;
  std::string body;
};

}  // namespace payd
