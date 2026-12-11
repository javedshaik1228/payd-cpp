# Reference code

The public headers of the finished service, straight from the repository,
in milestone order. Read a header before you write its milestone: the
API and its comments are most of the specification. The implementations
are in [`src/`](https://github.com/javedshaik1228/payd-cpp/tree/main/src)
and the tests in
[`tests/`](https://github.com/javedshaik1228/payd-cpp/tree/main/tests).

## Milestone 1 · Money

??? note "`include/payd/error.hpp`"
    ```cpp
    --8<-- "include/payd/error.hpp"
    ```

??? note "`include/payd/money.hpp`"
    ```cpp
    --8<-- "include/payd/money.hpp"
    ```

## Milestone 2 · Ledger

??? note "`include/payd/ledger.hpp`"
    ```cpp
    --8<-- "include/payd/ledger.hpp"
    ```

## Milestone 3 · Payments

??? note "`include/payd/merchant.hpp`"
    ```cpp
    --8<-- "include/payd/merchant.hpp"
    ```

??? note "`include/payd/payment.hpp`"
    ```cpp
    --8<-- "include/payd/payment.hpp"
    ```

??? note "`tests/fakes.hpp`: the test doubles"
    ```cpp
    --8<-- "tests/fakes.hpp"
    ```

## Milestone 4 · HTTP API

??? note "`include/payd/sha256.hpp`"
    ```cpp
    --8<-- "include/payd/sha256.hpp"
    ```

??? note "`include/payd/ratelimit.hpp`"
    ```cpp
    --8<-- "include/payd/ratelimit.hpp"
    ```

??? note "`include/payd/http_types.hpp`"
    ```cpp
    --8<-- "include/payd/http_types.hpp"
    ```

??? note "`include/payd/idempotency.hpp`"
    ```cpp
    --8<-- "include/payd/idempotency.hpp"
    ```

??? note "`include/payd/api.hpp`"
    ```cpp
    --8<-- "include/payd/api.hpp"
    ```

## Milestone 5 · Outbox and webhooks

??? note "`include/payd/outbox.hpp`"
    ```cpp
    --8<-- "include/payd/outbox.hpp"
    ```

??? note "`include/payd/webhook.hpp`"
    ```cpp
    --8<-- "include/payd/webhook.hpp"
    ```

## Milestone 6 · The service

??? note "`include/payd/http_server.hpp`"
    ```cpp
    --8<-- "include/payd/http_server.hpp"
    ```

??? note "`include/payd/app.hpp`"
    ```cpp
    --8<-- "include/payd/app.hpp"
    ```

??? note "`app/main.cpp`"
    ```cpp
    --8<-- "app/main.cpp"
    ```
