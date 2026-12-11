#pragma once
// Errors as values, the way payd's Go version returns (T, error).
//
// C++23 has std::expected; this project targets C++20, so Result<T> is a
// small expected of our own: either a T or an Error, checked by the caller.
// Exceptions stay for programming errors (a bug, not a business outcome).

#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace payd {

// Errc is the closed set of failures callers branch on, like Go's sentinel
// errors (ErrInsufficientFunds and friends). Messages add detail; code
// never parses them.
enum class Errc {
  invalid_amount,
  unknown_currency,
  currency_mismatch,
  overflow,
  not_found,
  duplicate,
  unbalanced,
  insufficient_funds,
  invalid_state,
  conflict,
  declined,
  unavailable,
  unauthorized,
  rate_limited,
  bad_request,
  idempotency_mismatch,
};

std::string_view to_string(Errc c) noexcept;

struct Error {
  Errc code;
  std::string message;

  bool is(Errc c) const noexcept { return code == c; }
};

// Thrown by Result::value() on an error: reaching it is a bug in the caller.
class BadResultAccess : public std::logic_error {
 public:
  explicit BadResultAccess(const Error& e) : std::logic_error(std::string(to_string(e.code)) + ": " + e.message) {}
};

// Unexpected wraps an Error so it converts to any Result<T>.
struct Unexpected {
  Error error;
};

inline Unexpected fail(Errc code, std::string message) { return Unexpected{Error{code, std::move(message)}}; }
inline Unexpected fail(Error e) { return Unexpected{std::move(e)}; }

template <class T>
class [[nodiscard]] Result {
 public:
  Result(T value) : v_(std::move(value)) {}  // NOLINT: implicit, like expected
  Result(Unexpected u) : v_(std::move(u.error)) {}  // NOLINT

  bool ok() const noexcept { return v_.index() == 0; }
  explicit operator bool() const noexcept { return ok(); }

  T& value() & {
    if (!ok()) throw BadResultAccess(std::get<1>(v_));
    return std::get<0>(v_);
  }
  const T& value() const& {
    if (!ok()) throw BadResultAccess(std::get<1>(v_));
    return std::get<0>(v_);
  }
  T&& value() && {
    if (!ok()) throw BadResultAccess(std::get<1>(v_));
    return std::move(std::get<0>(v_));
  }
  T& operator*() & { return value(); }
  const T& operator*() const& { return value(); }
  T* operator->() { return &value(); }
  const T* operator->() const { return &value(); }

  const Error& error() const {
    if (ok()) throw std::logic_error("Result::error() on a value");
    return std::get<1>(v_);
  }

 private:
  std::variant<T, Error> v_;
};

template <>
class [[nodiscard]] Result<void> {
 public:
  Result() = default;
  Result(Unexpected u) : err_(std::move(u.error)), ok_(false) {}  // NOLINT

  bool ok() const noexcept { return ok_; }
  explicit operator bool() const noexcept { return ok_; }
  void value() const {
    if (!ok_) throw BadResultAccess(err_);
  }
  const Error& error() const {
    if (ok_) throw std::logic_error("Result::error() on a value");
    return err_;
  }

 private:
  Error err_{Errc::bad_request, {}};
  bool ok_ = true;
};

}  // namespace payd
