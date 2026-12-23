// SPDX-License-Identifier: MIT
// VCDIFF (RFC 3284) patches as xdelta3 writes them (.xdelta, .vcdiff): the application header that names the files, the
// Adler-32 of each target window, and liblzma secondary compression. Written for this project from the RFC and the format
// xdelta3 documents. Pure functions over bytes.
//
// How "the player's file is checked": every window must carry its checksum, and the patch must copy from the source file.
// A different source then gives a different window and is refused; nothing half-patched is ever returned.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "desmm/error.hpp"

namespace desmm {

struct VcdiffInfo {
    std::string target_name;    // from the application header, base name only; "" when the patch has none
    std::string source_name;    // likewise
    uint64_t target_size = 0;   // the sum of the windows
    uint64_t source_needed = 0; // the source must be at least this long
    bool uses_source = false;   // at least one window copies from the source file
    bool checksummed = false;   // every window carries an Adler-32
};

bool is_vcdiff(std::string_view bytes);
bool is_vcdiff_name(const std::string& file_name);   // .xdelta, .xdelta3, .vcdiff

/// Walks the header and the window headers (nothing is decoded). ErrorCode::ConvertDamaged when it is not a readable patch.
Result<VcdiffInfo> vcdiff_inspect(std::string_view patch);

/// The patched file. ConvertMismatch: the source is not the file this patch was made from (too short or a checksum that does
/// not match). ConvertDamaged: the patch itself cannot be read, or uses something this decoder does not have (DJW or FGK
/// secondary compression, a custom code table), or has no checksums. `max_target` bounds the result.
Result<std::string> vcdiff_apply(std::string_view source, std::string_view patch, uint64_t max_target = 256ull << 20);

}  // namespace desmm
