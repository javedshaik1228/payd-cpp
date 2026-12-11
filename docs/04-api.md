# Milestone 4 · The HTTP API

The service gets its public API. You keep it independent of any HTTP
library: it takes a plain `HttpRequest` and returns an `HttpResponse`, so
its tests call `Api::handle` directly, without sockets. Milestone 6 plugs
a real server in front.

**Files:** `include/payd/sha256.hpp`, `src/sha256.cpp`,
`include/payd/ratelimit.hpp`, `src/ratelimit.cpp`,
`include/payd/http_types.hpp`, `include/payd/idempotency.hpp`,
`src/idempotency.cpp`, `include/payd/api.hpp`, `src/api.cpp`.
**Tests:** `tests/m4_api_test.cpp`.

## What to build

- **SHA-256 and HMAC-SHA256**, from FIPS 180-4 and RFC 2104. Go has them in
  the standard library. C++ has nothing, so a real service links OpenSSL or
  BoringSSL. Writing them once teaches you what the API keys and
  webhook signatures rest on. Add `constant_time_equal` for comparing
  signatures.
- **`RateLimiter`**: a token bucket stored as GCRA's single theoretical
  arrival time per key, in integer nanoseconds, with an injectable clock.
  Returns allowed or the wait until the next token.
- **`IdempotencyStore`**: per merchant and key, the request's fingerprint
  and, once done, its response. `begin` says started, replay, in flight or
  mismatch. `complete` stores the response. `abandon` forgets a key after a
  5xx, so a retry does the work.
- **`Api::handle`** runs the middleware chain in the Go version's order:

    1. the request ID (echo `X-Request-Id`, or make one)
    2. authentication (a `Bearer` key, hashed, then found in the directory)
    3. the rate limit (429 with `Retry-After`)
    4. idempotency for POSTs
    5. the route.

    Any exception becomes a 500.
- **Routes**: create, get, capture, void, refund, balance, and an
  unauthenticated `/healthz`. The API decodes bodies strictly: an unknown
  field is a 400.
- **Errors** are RFC 9457 problem details (`application/problem+json`),
  with each `Errc` mapped to one status in one function.

## What the tests check

- SHA-256 and HMAC against the standard vectors (including a million
  `a`s, and a key longer than the block).
- The limiter allows a burst of 5 at 2/s, with a `Retry-After` of exactly
  500ms. Refill stops at the burst. At 10/s over ten seconds, exactly 100 of
  1000 requests pass, so there is no float drift.
- The API end to end on structs:
    - authentication, and a full create-capture-refund flow with the right
      balance
    - the status for each kind of bad request, and 404 for another
      merchant's payment
    - `Idempotent-Replayed: true` on replayed responses, and no replay of a
      503
    - `Retry-After` on each 429.

## Compared with Go

| | Go (`internal/httpapi`) | C++ (here) |
|---|---|---|
| Testing handlers | `httptest.NewRecorder`, in the standard library | Your own request/response structs, so the API needs no server to test |
| Middleware | `func(http.Handler) http.Handler`, chained | Steps in `handle`, in order. A chain of `std::function` also works |
| JSON | `encoding/json`, `DisallowUnknownFields` | nlohmann/json, and checking the fields by hand |
| Hashing | `crypto/sha256`, `crypto/hmac`, `hmac.Equal` | Written here, and `constant_time_equal` by hand |
| Recovering from a bug | `recover()` in a deferred function | `catch (...)` around the handler |
| Time in tests | `testing/synctest` fakes the clock | An injected `std::function` clock |

Things to be able to explain afterwards:

1. Why the merchant comes from the API key and never from the body.
2. Why the store keeps a fingerprint of each request, and why it abandons a
   5xx instead of storing it.
3. Why `constant_time_equal`, and why the key lookup by hash doesn't need
   one.
