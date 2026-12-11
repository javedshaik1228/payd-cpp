#include "payd/error.hpp"

namespace payd {

std::string_view to_string(Errc c) noexcept {
  switch (c) {
    case Errc::invalid_amount: return "invalid_amount";
    case Errc::unknown_currency: return "unknown_currency";
    case Errc::currency_mismatch: return "currency_mismatch";
    case Errc::overflow: return "overflow";
    case Errc::not_found: return "not_found";
    case Errc::duplicate: return "duplicate";
    case Errc::unbalanced: return "unbalanced";
    case Errc::insufficient_funds: return "insufficient_funds";
    case Errc::invalid_state: return "invalid_state";
    case Errc::conflict: return "conflict";
    case Errc::declined: return "declined";
    case Errc::unavailable: return "unavailable";
    case Errc::unauthorized: return "unauthorized";
    case Errc::rate_limited: return "rate_limited";
    case Errc::bad_request: return "bad_request";
    case Errc::idempotency_mismatch: return "idempotency_mismatch";
  }
  return "unknown";
}

}  // namespace payd
