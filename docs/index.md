# payd in C++

`payd`, the payments and double-entry ledger service from
[Go for C++ Engineers](https://javedshaik1228.github.io/go-for-cpp-engineers/),
built again in C++20. It's two things at once:

- **A capstone you build**, in six milestones. Each has tests you copy
  into your own workspace and make pass, and a guide that says what to
  build and what the tests check.
- **A reference port.** The code in `include/` and `src/` is the finished
  service, written to be read next to the Go version, with the
  differences called out where they matter.

[Set up your workspace](workspace.md){ .md-button .md-button--primary }
[Go and C++ side by side](go-vs-cpp.md){ .md-button }

## What `payd` does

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

| # | Milestone | What you build |
|---|---|---|
| 1 | [Money](01-money.md) | `Result<T>`, currencies, overflow-checked integer amounts, parsing and formatting |
| 2 | [Ledger](02-ledger.md) | Accounts, balanced entries, all-or-nothing posting, no-overdraft accounts, thread safety |
| 3 | [Payments](03-payments.md) | Merchants, the state machine, authorize, capture, void, refund, idempotency, busy marking |
| 4 | [HTTP API](04-api.md) | SHA-256 and HMAC, GCRA rate limiting, idempotency keys, routes, problem+json |
| 5 | [Outbox and webhooks](05-events.md) | The outbox, signed webhooks, retries with full jitter, dead letters |
| 6 | [The service](06-service.md) | cpp-httplib server, a background worker, ordered shutdown, signals |

Each milestone builds on the ones before it, and CI builds each one on its
own, so a workspace that stops at milestone 3 is a working, tested
library.

## Build and run the reference

You need CMake 3.25 or newer and a C++20 compiler: GCC 13+, Clang 17+,
Apple Clang 15+ or Visual Studio 2022. CMake downloads the dependencies
(GoogleTest, nlohmann/json, cpp-httplib) at configure time.

```sh
git clone https://github.com/javedshaik1228/payd-cpp.git && cd payd-cpp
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

`-DPAYD_MILESTONE=N` builds milestones 1 to N only.
`-DPAYD_SANITIZE=thread` (or `address,undefined`) builds with a sanitizer
on GCC and Clang.

## Checked on every push

GCC and Clang on Linux, Apple Clang on macOS and MSVC on Windows, all with
warnings as errors; the tests under ThreadSanitizer, and under
AddressSanitizer with UndefinedBehaviorSanitizer; and each milestone built
and tested on its own.
