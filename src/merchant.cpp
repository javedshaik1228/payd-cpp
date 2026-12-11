#include "payd/merchant.hpp"

#include <mutex>

namespace payd {

Result<void> MerchantDirectory::add(Merchant m) {
  if (m.id.empty()) return fail(Errc::bad_request, "merchant id is empty");
  if (m.fee_bps < 0 || m.fee_bps > 10000) return fail(Errc::bad_request, "fee_bps must be 0..10000");
  std::unique_lock lock(mu_);
  if (by_id_.contains(m.id)) return fail(Errc::duplicate, "merchant " + m.id + " already exists");
  if (!m.api_key_hash.empty()) {
    if (id_by_key_.contains(m.api_key_hash)) return fail(Errc::duplicate, "API key already in use");
    id_by_key_.emplace(m.api_key_hash, m.id);
  }
  auto id = m.id;
  by_id_.emplace(std::move(id), std::move(m));
  return {};
}

Result<Merchant> MerchantDirectory::get(std::string_view id) const {
  std::shared_lock lock(mu_);
  auto it = by_id_.find(id);
  if (it == by_id_.end()) return fail(Errc::not_found, "no merchant " + std::string(id));
  return it->second;
}

Result<Merchant> MerchantDirectory::by_key_hash(std::string_view key_hash) const {
  std::shared_lock lock(mu_);
  auto it = id_by_key_.find(key_hash);
  if (it == id_by_key_.end()) return fail(Errc::unauthorized, "unknown API key");
  return by_id_.find(it->second)->second;
}

}  // namespace payd
