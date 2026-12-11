#pragma once
// Idempotency keys at the HTTP edge: a retried POST with the same key gets
// the first response back instead of doing the work twice. The Go version
// is internal/idempotency.

#include <map>
#include <mutex>
#include <string>
#include <string_view>

#include "payd/http_types.hpp"

namespace payd {

class IdempotencyStore {
 public:
  enum class Outcome {
    started,    // first time: do the work, then complete() or abandon()
    replay,     // done before: send back response
    in_flight,  // the first request hasn't finished: 409
    mismatch,   // same key, different request: 422
  };
  struct Begin {
    Outcome outcome;
    HttpResponse response;  // set for replay
  };

  // begin claims key (already scoped to the merchant) for a request whose
  // fingerprint is a hash of its method, path and body.
  Begin begin(std::string_view key, std::string_view fingerprint);
  // complete stores the response for replays.
  void complete(std::string_view key, const HttpResponse& response);
  // abandon releases the key after a failure worth retrying (a 5xx).
  void abandon(std::string_view key);

 private:
  struct Record {
    std::string fingerprint;
    bool done = false;
    HttpResponse response;
  };
  std::mutex mu_;
  std::map<std::string, Record, std::less<>> records_;
};

}  // namespace payd
