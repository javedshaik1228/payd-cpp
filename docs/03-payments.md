# Milestone 3 · Payments

Now `payd` takes payments: authorize with the bank, capture the money,
void an authorization, refund some or all of it. The bank and the risk
check sit behind interfaces, every movement of money goes through the
ledger, and every change emits an event.

**Files:** `include/payd/merchant.hpp`, `src/merchant.cpp`,
`include/payd/payment.hpp`, `src/payment.cpp`.
**Tests:** `tests/m3_payment_test.cpp` and `tests/fakes.hpp`.

## What to build

- **`MerchantDirectory`**: merchants by ID and by API-key hash (used from
  milestone 4), behind a shared mutex. Fees are 0 to 10000 basis points.
- **The state machine**: `pending → authorized | declined | failed`,
  `authorized → captured | voided`, `captured → refunded` once fully
  refunded. `can_transition` encodes it.
- **The ports**, abstract classes: `Acquirer` (the bank), `RiskEngine`,
  `EventSink`. The service holds references. Tests give it fakes.
- **`PaymentService`**:
    - `create` checks the amount and the merchant, and claims the idempotency
      key and an ID under the lock. Then it asks risk and the bank. A risk
      score of 80 or more declines, and no risk answer fails closed. From the
      bank, `Errc::declined` declines and any other error fails. `create`
      returns declined and failed payments as payments, not as errors.
    - `capture` posts receivable +amount, merchant −(amount − fee), fees
      −fee. `refund` takes the money from the merchant's balance **before**
      asking the bank, and puts it back if the bank fails.
    - Every bank call carries an idempotency key derived from the payment:
      `pay_000001/capture`.

### Never hold a lock across a call to the bank

The bank takes hundreds of milliseconds. Holding the service's mutex that
long serialises every payment. Instead, `begin` checks the state and marks
the payment **busy** under the lock. The bank call happens without the lock.
Then `finish` applies the result, clears busy, increments the version and
publishes the event, under the lock. A second operation on a busy payment
gets `Errc::conflict` and never reaches the bank.

## What the tests check

- The transitions, and that merchant lookups and duplicate keys behave.
- Create authorizes and publishes `payment.authorized`, with an idempotency
  key on the bank call. A risk decline skips the bank. Bank declines, bank
  outages and risk outages each give the right status.
- The same idempotency key returns the same payment. A different amount is
  `idempotency_mismatch`. Keys are per merchant.
- Capture posts the fee split. A failed capture leaves the payment
  authorized, and you can try it again.
- Partial and full refunds. A refund larger than the merchant's balance
  never gets to the bank. A bank failure reverses the ledger hold.
- Another merchant's payment is `not_found`, never `forbidden`.
- Sixteen threads capturing one payment: exactly one bank call, one
  ledger entry.

## Compared with Go

| | Go (`internal/payment`) | C++ (here) |
|---|---|---|
| Ports | Small interfaces, satisfied implicitly | Abstract classes with virtual functions, inherited explicitly |
| Fakes | A struct with the right methods | A class deriving from the port, `override` on each method |
| Concurrency guard | Optimistic version check in Postgres (`WHERE version = $n`) | A `busy` flag and a version under one mutex, in memory |
| Calling out under a lock | Same rule: never | Same rule, and a mutex held across a callback is how C++ services deadlock |
| Owning the dependencies | Pointers in a struct, GC decides lifetime | References: whoever constructs the service owns the ledger and the ports, and must outlive it |

Things to be able to explain afterwards:

1. Why the refund debits the merchant before calling the bank, and what
   happens on each failure path (a two-step saga).
2. What the `busy` flag prevents that the mutex alone can't.
3. Why "not found" for another merchant's payment, rather than 403.
