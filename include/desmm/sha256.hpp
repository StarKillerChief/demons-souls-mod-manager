// SPDX-License-Identifier: MIT
// SHA-256 (FIPS 180-4), self-contained. Adapted from the BOLETARIA mod platform core (MIT).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

#include "desmm/error.hpp"

namespace desmm {

class Sha256 {
public:
    Sha256();
    void update(const void* data, size_t len);
    void update(std::string_view s) { update(s.data(), s.size()); }
    std::array<uint8_t, 32> finish();   // the object must not be reused afterwards
    std::string finish_hex();

private:
    void block(const uint8_t* p);
    uint32_t h_[8];
    uint8_t buf_[64];
    size_t buf_len_ = 0;
    uint64_t total_ = 0;
};

std::string sha256_hex(std::string_view data);
std::string to_hex(const uint8_t* p, size_t n);
/// True for exactly 64 hex digits.
bool is_sha256_hex(std::string_view s);
/// Lower-cases `s`; returns it unchanged if it is not a valid digest.
std::string normalize_sha256_hex(std::string_view s);

/// Streams a file through SHA-256.
Result<std::string> sha256_file(const std::filesystem::path& p);

}  // namespace desmm
