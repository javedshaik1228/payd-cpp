# payd-cpp

**Site: [javedshaik1228.github.io/payd-cpp](https://javedshaik1228.github.io/payd-cpp/)**

`payd`, the payments and double-entry ledger service from
[Go for C++ Engineers](https://github.com/javedshaik1228/go-for-cpp-engineers),
built again in C++20. It's two things in one repository:

- **A capstone you build**, in six milestones. Each milestone has tests that
  you copy into your own workspace and make pass. Each also has a guide that
  says what to build and what the tests check.
- **A reference port.** The code in `include/` and `src/` is the finished
  service. Read it next to the Go version, package by package: the guides
  name the differences where they matter.

```text
POST /v1/payments          {"amount": "25.00", "currency": "USD"}
POST /v1/payments/{id}/capture
POST /v1/payments/{id}/refunds   {"amount": "5.00"}
GET  /v1/balance?currency=USD
        │
        ▼
 auth (hashed API keys) → rate limit (GCRA) → idempotency keys → routes
        │
        ▼
 PaymentService ── risk, bank (ports) ── Ledger (double entry, no overdraft)
        │
        ▼
 Outbox → relay → Dispatcher → signed webhooks, retried with jitter, dead letters
```

## The milestones

| # | Milestone | What you build | Guide |
|---|---|---|---|
| 1 | Money | `Result<T>`, currencies, overflow-checked integer amounts, parsing and formatting | [docs/01-money.md](docs/01-money.md) |
| 2 | Ledger | Accounts, balanced entries, all-or-nothing posting, no-overdraft accounts, thread safety | [docs/02-ledger.md](docs/02-ledger.md) |
| 3 | Payments | Merchants, the state machine, authorize, capture, void, refund, idempotency, busy marking | [docs/03-payments.md](docs/03-payments.md) |
| 4 | HTTP API | SHA-256 and HMAC, GCRA rate limiting, idempotency keys, routes, problem+json | [docs/04-api.md](docs/04-api.md) |
| 5 | Events | The outbox, signed webhooks, retries with full jitter, dead letters | [docs/05-events.md](docs/05-events.md) |
| 6 | Service | cpp-httplib server, a background worker, ordered shutdown, signals | [docs/06-service.md](docs/06-service.md) |

Start with [setting up your workspace](docs/workspace.md). The
[Go and C++ side by side](docs/go-vs-cpp.md) page collects the
differences the milestones run into.

## Build and run the reference

You need CMake 3.25 or newer and a C++20 compiler: GCC 13+, Clang 17+,
Apple Clang 15+ or Visual Studio 2022. CMake downloads the dependencies
(GoogleTest, nlohmann/json, cpp-httplib) at configure time.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/payd            # build\Debug\payd.exe on Windows
```

```sh
curl -s -X POST localhost:8080/v1/payments \
  -H 'Authorization: Bearer sk_test_dev_m42' -H 'Idempotency-Key: order-1' \
  -d '{"amount":"25.00","currency":"USD"}'
```

`PAYD_MILESTONE=N` builds milestones 1 to N only:
`cmake -S . -B build -DPAYD_MILESTONE=3`. `PAYD_SANITIZE=thread` (or
`address,undefined`) builds with a sanitizer on GCC and Clang.

## Layout

```text
include/payd/   the public headers, one per component
src/            their implementations
app/main.cpp    the service binary (milestone 6)
tests/mN_*.cpp  each milestone's tests; tests/fakes.hpp is shared from milestone 3
cmake/          dependencies and warning flags
docs/           the milestone guides
```

## CI

Every push does three things:

- It builds with GCC and Clang on Linux, Apple Clang on macOS and MSVC on
  Windows, all with warnings as errors.
- It runs the tests under ThreadSanitizer, and under AddressSanitizer with
  UndefinedBehaviorSanitizer.
- It builds each milestone on its own, the way a learner's workspace grows.

## Licence

[MIT](LICENSE).
