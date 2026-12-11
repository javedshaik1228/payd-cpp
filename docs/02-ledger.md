# Milestone 2 · Ledger

The ledger is where `payd` keeps the truth about money. Double entry:
every entry is a set of postings that sum to zero per currency, so money
moves but is never created or lost. You build it all-or-nothing and safe
for concurrent use.

**Files:** `include/payd/ledger.hpp`, `src/ledger.cpp`.
**Tests:** `tests/m2_ledger_test.cpp`.

## What to build

```cpp
enum class AccountKind { asset, liability, revenue };
struct Account { std::string id; AccountKind kind; Currency currency; bool no_overdraft; };
struct Posting { std::string account; Amount amount; };  // + debit, - credit
struct Entry   { std::uint64_t id; std::string description; std::vector<Posting> postings; time_point at; };

class Ledger {
  Result<void>    open(Account);
  Result<Account> account(std::string_view id) const;
  Result<Entry>   post(std::string description, std::vector<Posting>);
  Result<Amount>  balance(std::string_view account) const;
  std::vector<Entry> history(std::string_view account) const;
};
```

- **Sign convention:** a posting is a debit when positive, a credit when
  negative. The ledger reports each balance in the account's normal
  direction: assets as debits minus credits, liabilities and revenue as
  credits minus debits. So a merchant (a liability: money we owe them)
  shows a positive balance after a capture credits them.
- **`post` checks, then applies, in two phases.** Phase one checks
  everything and computes every new balance without changing anything. It
  checks for:

    - at least two postings, all to known accounts
    - each posting in its account's currency, and no zero postings
    - a zero sum per currency
    - no balance overflow, and no overdraft on a `no_overdraft` account.

    Phase two applies. A failure in phase one leaves the ledger exactly as
    it was.
- **Concurrency:** a `std::shared_mutex`. `post` and `open` take it
  exclusively. `balance`, `account` and `history` share it.
- **`history` returns copies.** A caller must not be able to change the
  ledger's own entries through what it returns.

A `Ledger` holds a mutex, so it can't be copied or moved. For that reason,
the tests set one up in place. Your code must do the same.

## What the tests check

- Opening an account twice is `duplicate`. Unknown accounts are `not_found`.
- A $100 capture with a $2.90 fee leaves receivable 100.00, merchant
  97.10 and fees 2.90.
- The ledger refuses unbalanced, single-posting, wrong-currency and zero
  postings, and they leave no history.
- A refund larger than a no-overdraft balance is `insufficient_funds`.
- An entry whose second posting would overflow changes nothing, not even
  the first account.
- Eight threads posting at once keep the books balanced (run this one
  under ThreadSanitizer).

## Compared with Go

| | Go (`internal/ledger`) | C++ (here) |
|---|---|---|
| Reader-writer lock | `sync.RWMutex` | `std::shared_mutex` with `std::shared_lock` / `std::unique_lock` |
| A struct holding a lock | Copying it is a `go vet` warning | Copying it doesn't compile: the mutex deletes the copy constructor |
| Returning internals | Slices alias: copy before returning | A returned `std::vector<Entry>` is already a copy. A returned reference or `span` would alias |
| Map with string keys, looked up by view | `map[string]T`, any string | `std::map<std::string, T, std::less<>>` so `find(std::string_view)` doesn't allocate |
| Race detection | `go test -race` | `-DPAYD_SANITIZE=thread` |

Things to be able to explain afterwards:

1. Why check-then-apply instead of applying postings one by one and undoing
   on failure.
2. Where a deadlock could appear if `post` locked accounts individually. And
   the usual fix: lock in a fixed order, as the Go version's Postgres store
   does with `ORDER BY id FOR UPDATE`.
3. Why `history` copies, and what it costs.
