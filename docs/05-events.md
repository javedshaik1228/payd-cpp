# Milestone 5 · The outbox and webhooks

Merchants learn what happened to their payments by webhook. Two problems:
an event must never be lost or announce something that didn't happen, and
a merchant's endpoint will be slow, down or wrong. You build the outbox,
signed deliveries, retries with full jitter, and dead letters.

**Files:** `include/payd/outbox.hpp`, `src/outbox.cpp`,
`include/payd/webhook.hpp`, `src/webhook.cpp`.
**Tests:** `tests/m5_events_test.cpp`.

## What to build

- **`Outbox`** is the payment service's `EventSink`. `publish` appends a
  message with a sequence number and a JSON payload
  (`{"id": "evt_1", "type": ..., "data": {payment}}`). `drain` hands
  pending messages to a callback in order and removes the ones it accepts,
  stopping at the first refusal so nothing is skipped. It calls the
  callback **without** holding the lock.
- **`sign` and `verify`**: the `Payd-Signature` header is
  `t=<unix>,v1=<hex HMAC of "<unix>.<body>">`. `verify` parses it,
  recomputes, compares in constant time, and refuses timestamps outside a
  tolerance (replays).
- **`Dispatcher`** turns outbox messages into deliveries for merchants
  with a webhook URL. `deliver_due(now)` attempts every delivery that's
  due, outside the lock, with headers `Payd-Signature`, `Payd-Event` and
  `Payd-Delivery` (the receiver's idempotency key). 2xx is done; 410 Gone
  is permanent; anything else retries after a random wait in
  `[0, min(max, base × 2^(n−1))]` (full jitter), until `max_attempts`,
  then the delivery is dead-lettered.
- **`relay_once`** moves everything pending from the outbox into the
  dispatcher.

The dispatcher has no threads: tests call `deliver_due` with any `now`
they like, and milestone 6 calls it from a worker loop. That's the same
design as the Go version's `DrainOnce`, and it's why these tests are
instant and deterministic.

## What the tests check

- Signatures verify; a changed body, a wrong secret, an old timestamp and
  a malformed header don't.
- The outbox keeps order and stops at the first refusal; payloads are the
  event as JSON.
- Deliveries are signed so a merchant can verify them; merchants without a
  URL get nothing; failures retry only when due, then dead-letter after
  four attempts with the last error; 410 dead-letters at once.
- Backoff never exceeds its cap and uses the whole range.
- From `create` and `capture` to two webhooks, in order, through the relay.

## Compared with Go

| | Go (`internal/outbox`, `internal/webhook`) | C++ (here) |
|---|---|---|
| Outbox storage | A Postgres table in the payment's transaction | A `std::deque` in memory: the pattern, not the durability |
| Random jitter | `math/rand/v2`, seeded per process | `std::mt19937_64` seeded in config, so tests reproduce |
| Durations | `time.Duration`, one type | `std::chrono` durations of several types; conversions are explicit where they lose precision |
| Callbacks | A `func(Message) error` | `std::function<bool(const OutboxMessage&)>` |

Things to be able to explain afterwards:

1. Why the outbox and not "commit, then publish" (or the reverse).
2. Why full jitter rather than plain exponential backoff.
3. Why deliveries are at least once, and what `Payd-Delivery` lets a
   merchant do about it.
