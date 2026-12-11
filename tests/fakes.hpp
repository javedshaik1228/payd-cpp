#pragma once
// Test doubles for the payment service's ports, shared by milestones 3 to 6.

#include <atomic>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "payd/payment.hpp"

namespace payd::test {

// FakeAcquirer approves everything unless told otherwise, and counts calls.
class FakeAcquirer : public Acquirer {
 public:
  Result<std::string> authorize(const Payment& p, std::string_view key) override {
    std::lock_guard lock(mu);
    ++authorizations;
    keys.emplace_back(key);
    if (decline_next) {
      decline_next = false;
      return fail(Errc::declined, "do not honour");
    }
    if (unavailable) return fail(Errc::unavailable, "bank timed out");
    return "ref_" + p.id;
  }
  Result<void> capture(std::string_view, const Amount&, std::string_view key) override {
    ++captures;  // atomic: counted outside the lock on purpose, see the race test
    std::lock_guard lock(mu);
    keys.emplace_back(key);
    if (unavailable) return fail(Errc::unavailable, "bank timed out");
    return {};
  }
  Result<void> refund(std::string_view, const Amount&, std::string_view key) override {
    std::lock_guard lock(mu);
    ++refunds;
    keys.emplace_back(key);
    if (unavailable) return fail(Errc::unavailable, "bank timed out");
    return {};
  }
  Result<void> void_authorization(std::string_view, std::string_view key) override {
    std::lock_guard lock(mu);
    ++voids;
    keys.emplace_back(key);
    return {};
  }

  std::mutex mu;
  bool decline_next = false;
  bool unavailable = false;
  int authorizations = 0, refunds = 0, voids = 0;
  std::atomic<int> captures{0};
  std::vector<std::string> keys;
};

class FixedRisk : public RiskEngine {
 public:
  Result<int> score(const Payment&) override {
    if (broken) return fail(Errc::unavailable, "risk service down");
    return value;
  }
  int value = 10;
  bool broken = false;
};

class RecordingSink : public EventSink {
 public:
  void publish(const Event& e) override {
    std::lock_guard lock(mu);
    events.push_back(e);
  }
  std::vector<std::string> types() {
    std::lock_guard lock(mu);
    std::vector<std::string> out;
    for (const auto& e : events) out.push_back(e.type);
    return out;
  }
  std::mutex mu;
  std::vector<Event> events;
};

}  // namespace payd::test
