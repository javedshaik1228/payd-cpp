#pragma once
// SHA-256 and HMAC-SHA256, written out (FIPS 180-4, RFC 2104) so the
// project has no crypto dependency. Go has crypto/sha256 and crypto/hmac in
// the standard library; C++ has nothing, so real services link OpenSSL or
// BoringSSL. These are tested against the standard test vectors.

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace payd {

using Digest = std::array<std::uint8_t, 32>;

Digest sha256(std::string_view data);
Digest hmac_sha256(std::string_view key, std::string_view message);
std::string to_hex(const Digest& d);

// constant_time_equal compares two strings in time that depends only on
// their length, so an attacker can't learn a signature byte by byte from
// response times. Go: hmac.Equal / subtle.ConstantTimeCompare.
bool constant_time_equal(std::string_view a, std::string_view b) noexcept;

}  // namespace payd
