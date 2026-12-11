#pragma once
// Merchants: who gets paid, what they're charged, and where their webhooks
// go. The Go version is internal/merchant.

#include <cstdint>
#include <map>
#include <shared_mutex>
#include <string>
#include <string_view>

#include "payd/error.hpp"

namespace payd {

struct Merchant {
  std::string id;
  std::string name;
  std::string api_key_hash;  // hex SHA-256 of the API key (milestone 4)
  std::string webhook_url;
  std::string webhook_secret;
  std::int64_t fee_bps = 0;  // 290 = 2.90%
};

// MerchantDirectory is an in-memory merchant store, safe for concurrent use.
class MerchantDirectory {
 public:
  Result<void> add(Merchant m);
  Result<Merchant> get(std::string_view id) const;
  // by_key_hash finds the merchant whose api_key_hash matches.
  Result<Merchant> by_key_hash(std::string_view key_hash) const;

 private:
  mutable std::shared_mutex mu_;
  std::map<std::string, Merchant, std::less<>> by_id_;
  std::map<std::string, std::string, std::less<>> id_by_key_;
};

}  // namespace payd
