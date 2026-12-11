#pragma once
// The adapters between cpp-httplib and payd's plain HTTP structs.

#include <httplib.h>

#include "payd/api.hpp"
#include "payd/webhook.hpp"

namespace payd {

// mount routes every request on server to api.handle, and sets the server
// timeouts and body limit. Every timeout set: the defaults let a slow
// client hold a connection and a thread open (Slowloris).
void mount(httplib::Server& server, Api& api);

HttpRequest to_request(const httplib::Request& req);

// HttplibPoster sends webhooks with cpp-httplib's client. Only http://
// URLs: https needs cpp-httplib built with OpenSSL.
class HttplibPoster : public HttpPoster {
 public:
  Result<int> post(const std::string& url, const std::string& body,
                   const std::map<std::string, std::string>& headers) override;
};

}  // namespace payd
