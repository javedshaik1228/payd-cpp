# Milestone 6 · The service

Everything becomes one process. It has an HTTP server in front of the API, a
worker that relays the outbox and delivers webhooks, and a shutdown that
loses nothing. This is where C++ and Go differ most, because Go's runtime
does much of it for you.

**Files:** `include/payd/http_server.hpp`, `src/http_server.cpp`,
`include/payd/app.hpp`, `src/app.cpp`, `app/main.cpp`.
**Tests:** `tests/m6_app_test.cpp`.

## What to build

- **The adapter** (`mount`, `to_request`): every cpp-httplib request goes
  to `Api::handle`, header names lower-cased. Set every server timeout and
  a body limit: the defaults let a slow client hold a connection and a
  thread open.
- **`HttplibPoster`**, the real `HttpPoster`, with connect, read and write
  timeouts. Only `http://` URLs: `https` needs cpp-httplib built with
  OpenSSL.
- **`App`** owns every component, in dependency order (C++ destroys members
  in reverse), and a development merchant `m42`.
    - `start` binds (port 0 picks a free one) and starts the server thread.
      Then it **waits until the server is listening**, and starts the worker.
      (The server misses a `stop()` that comes before its listen loop
      starts, and then shutdown waits forever.)
    - The worker loops: relay, deliver, wait on a condition variable for
      the interval or a stop.
    - `shutdown` does three steps in order. It stops the server: the listen
      loop returns after in-flight requests finish. It stops the worker. Then
      it relays and delivers once more, so every event committed before the
      server stopped gets an attempt. It's idempotent, and the destructor
      calls it.
- **`main`**: configuration from the environment (`PAYD_ADDR`,
  `PAYD_DEV_API_KEY`, `PAYD_DEV_WEBHOOK_URL`), `SIGINT` and `SIGTERM` set
  a `volatile std::sig_atomic_t`, the main thread polls it, then shuts
  down.

## What the tests check

- Over real sockets: health, and a 401 without a key. Create with an
  idempotency key, and its replay. Capture. Two webhooks arrive at a local
  receiver, in order, with valid signatures.
- Shutdown runs `http_stopped`, `worker_stopped`, `outbox_flushed`, may be
  called twice, delivers the event committed just before it, and leaves
  nothing listening.
- The adapter lower-cases headers and copies the query.

## Compared with Go

| | Go (`cmd/payd`, `internal/app`) | C++ (here) |
|---|---|---|
| Signals | `signal.NotifyContext`: a context cancelled on SIGTERM | A handler that may only set a `volatile sig_atomic_t`. The main thread polls it |
| Server shutdown | `srv.Shutdown(ctx)` with a deadline | `Server::stop()`, with no deadline unless you build one |
| Background work | A goroutine and a context | A `std::thread`, a mutex, a condition variable and a flag (C++20's `std::jthread` and `stop_token` help, where your standard library has them) |
| Startup races | `net.Listen` before `Serve` makes the address known | `bind_to_any_port`, then wait until listening |
| Lifetime | The GC keeps everything alive as long as any goroutine refers to it | Member order and joining threads before destruction are on you |

Things to be able to explain afterwards:

1. Why the order is server, worker, flush. And what goes wrong in each other
   order.
2. Why a signal handler can't log, lock or allocate.
3. What would change to run three instances: shared stores, and one
   relay at a time (the Go course's Day 46).
