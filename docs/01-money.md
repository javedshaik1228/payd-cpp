# Milestone 1 · Money

Every payment system starts with a type for money, and most bugs in
young payment systems start there too. You build `Currency` and `Amount`:
integer minor units, a currency attached, and arithmetic that refuses to
give a wrong answer. And because C++20 has no `std::expected`, you first
build the small `Result<T>` every later milestone returns.

**Files:** `include/payd/error.hpp`, `src/error.cpp`,
`include/payd/money.hpp`, `src/money.cpp`.
**Tests:** `tests/m1_money_test.cpp`.

## What to build

### `Result<T>` and `Error`

A function that can fail returns `Result<T>`: either a `T` or an `Error`
with a code from the closed `Errc` enum and a message. Callers branch on
the code, never the message.

```cpp
Result<Amount> parse(std::string_view text, Currency c);

auto a = Amount::parse("12.34", usd);
if (!a) return fail(a.error());   // propagate, like Go's `if err != nil { return err }`
use(*a);
```

- `fail(Errc, message)` returns an `Unexpected` that converts to any
  `Result<T>`, so `return fail(...)` works in every function.
- `value()` on an error throws `BadResultAccess`: that's a bug in the
  caller, not a business outcome.
- `Result<void>` for operations with nothing to return.
- Mark the class `[[nodiscard]]`: ignoring a `Result` should need a
  visible `(void)`.

### `Currency` and `Amount`

- `Currency::from_code` knows USD, EUR, GBP, INR, SAR, AED (2 decimals),
  JPY (0) and KWD, BHD (3).
- `Amount` holds `int64_t` minor units: cents, fils, yen. Never a double.
- `parse` accepts `12.34`, `-0.50`, `1000`; rejects empty strings, a
  leading `+`, exponents, separators, a `.` without digits on both sides,
  and more decimals than the currency has.
- `add`, `sub`, `neg` fail with `Errc::overflow` or
  `Errc::currency_mismatch` instead of returning a wrong number.
- `percent_bps(290)` computes a 2.90% fee, rounded half away from zero,
  without overflowing in the middle.
- `format()` gives `"12.34"`; `to_string()` gives `"12.34 USD"`.

## What the tests check

- Round trips for 0-, 2- and 3-decimal currencies.
- Every malformed input in the list above is `invalid_amount`.
- The edges: `INT64_MAX` minor units parses, one more overflows; `INT64_MIN`
  parses (it has no positive twin) and formats correctly; adding to the
  maximum, subtracting from the minimum and negating the minimum all fail.
- Fees round correctly and `percent_bps(10000)` of `INT64_MAX` doesn't
  overflow.

## Compared with Go

| | Go (`internal/money`) | C++ (here) |
|---|---|---|
| Signed overflow | Defined: wraps around | **Undefined behaviour**: the optimiser may assume it never happens, so checking the result afterwards is too late |
| Checking it | `a > math.MaxInt64 - b` before adding | The same, before adding; `__builtin_add_overflow` exists on GCC and Clang but not MSVC |
| Errors | `(Amount, error)`, sentinel errors, `errors.Is` | `Result<Amount>`, an `Errc` enum, `error().is(...)` |
| Parsing `INT64_MIN` | Accumulate negatively, same trick | Same: `-9223372036854775808` only fits if you build it negative |

Things to be able to explain afterwards:

1. Why integer minor units and not `double`, in one sentence with an
   example.
2. Why `if (a + b < a)` is not an overflow check in C++ but works in Go.
3. What `[[nodiscard]]` buys you that Go's compiler gives you for free
   (an unused `err` is a compile error there only if the variable is unused;
   a dropped return value isn't).
