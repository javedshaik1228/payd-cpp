# Go and C++ side by side

The differences the milestones run into, in one place. Each row links to
where it bites.

| Topic | Go | C++20 | Where |
|---|---|---|---|
| Errors | `(T, error)`, `errors.Is` | `Result<T>` with an `Errc` code (C++23: `std::expected`) | [1](01-money.md) |
| Ignoring an error | A compile error only if the variable goes unused | `[[nodiscard]]` makes it a warning; `-Werror` makes it an error | [1](01-money.md) |
| Signed overflow | Defined: wraps | Undefined behaviour: check before the operation | [1](01-money.md) |
| Reader-writer lock | `sync.RWMutex` | `std::shared_mutex` | [2](02-ledger.md) |
| Copying a lock | `go vet` warns | Doesn't compile | [2](02-ledger.md) |
| Interfaces | Implicit, small | Abstract classes, explicit `override` | [3](03-payments.md) |
| Lifetimes | The garbage collector | References and member order: owners outlive users | [3](03-payments.md), [6](06-service.md) |
| Crypto | `crypto/sha256`, `crypto/hmac` in the standard library | Nothing standard: OpenSSL or your own | [4](04-api.md) |
| Testing HTTP | `httptest` | Plain request/response structs | [4](04-api.md) |
| Recovering from a bug in a handler | `recover()` | `catch (...)` | [4](04-api.md) |
| Fake time | `testing/synctest` | An injected clock | [4](04-api.md), [5](05-events.md) |
| Background work | Goroutine + context | `std::thread` + condition variable + flag | [6](06-service.md) |
| Signals | `signal.NotifyContext` | A handler that may only set a `sig_atomic_t` | [6](06-service.md) |
| Race detection | `go test -race` | ThreadSanitizer (`-DPAYD_SANITIZE=thread`) | [workspace](workspace.md) |
| Memory errors | Bounds checks, GC | AddressSanitizer and UndefinedBehaviorSanitizer | [workspace](workspace.md) |
| Dependencies | `go.mod`, the module proxy | CMake `FetchContent`, pinned release archives | [README](../README.md) |

## What C++ makes you decide that Go decides for you

- **Who owns what, and for how long.** `PaymentService` holds references
  to the ledger and its ports; `App` declares members in dependency order
  so they're destroyed in reverse. In Go, the garbage collector keeps
  anything alive that something still points to.
- **Which thread does what.** No runtime scheduler: every thread is
  started, signalled and joined by hand, and shutdown order is code you
  write and test.
- **What the compiler may assume.** Overflow, data races and dangling
  references are undefined behaviour: the program isn't just wrong, the
  optimiser may make it wrong in surprising ways. The sanitizers in CI are
  how you find out.

## What Go makes you give up that C++ keeps

- **Control over layout and allocation.** `Amount` is 16 bytes on the
  stack, always; the Go course spends a day on escape analysis to get the
  same.
- **Zero-cost abstractions you choose.** Templates (`Result<T>`) are
  resolved at compile time; Go's generics use dictionaries in some cases.
- **Deterministic destruction.** RAII releases locks, sockets and threads
  at a known point; Go has `defer` within a function, and finalizers you
  shouldn't rely on.
