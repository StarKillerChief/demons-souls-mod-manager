// SPDX-License-Identifier: MIT
// Small helpers shared by the core: UTF-8 paths, atomic file writes, timestamps, mod-name rules.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "desmm/error.hpp"

namespace desmm {

using Bytes = std::vector<uint8_t>;

std::string ascii_lower(std::string_view s);
/// Percent-encoding for one value of an address or a form: only letters, digits and "-_.~" stay as they are.
std::string url_encode(const std::string& s);
bool is_valid_utf8(std::string_view s);

/// UTF-8 <-> std::filesystem::path without locale surprises (all strings in the core and the ABI are UTF-8).
inline std::filesystem::path path_from_utf8(std::string_view s) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
inline std::string path_to_utf8(const std::filesystem::path& p) {
    const auto u = p.u8string();
    return std::string(u.begin(), u.end());
}
/// A path relative to `root`, '/' separated, UTF-8.
std::string generic_relative(const std::filesystem::path& p, const std::filesystem::path& root);

/// Case-insensitive (ASCII) three-way compare; ties broken by exact bytes, so the order is total and stable.
int compare_ci(std::string_view a, std::string_view b);

Result<std::string> read_text_file(const std::filesystem::path& p, uint64_t max_size = 64ull << 20);
/// Writes `data` to `<path>.tmp`, flushes it, and renames it over `path`.
Status write_file_atomic(const std::filesystem::path& path, std::string_view data);

int64_t unix_now();
/// "YYYYMMDD-HHMMSS" in UTC.
std::string format_stamp(int64_t unix_seconds);
std::optional<int64_t> parse_stamp(std::string_view stamp);

/// Folder names a mod may have (also what the game accepts): no path separators, no Windows-hostile characters,
/// not reserved, no trailing dot or space, not starting with a dot.
bool valid_mod_name(std::string_view name, std::string* why = nullptr);
/// Turns an archive file stem into a folder name (invalid characters replaced, ends trimmed). Never empty.
std::string sanitize_mod_name(std::string_view stem);
/// The mod's name from a downloaded file's name without its extension. Nexus adds the mod id, the version, the date and a
/// token ("Royal HUD-57-1-5-2-1745425010", "Icons V1.2 179 v1.2 2026-09-13T17-14Z 5e86luEcm"): those are cut, and for the
/// mods whose file name is not their title the Nexus title is given. Any other name comes back as it is.
std::string mod_title_of_file(std::string_view stem);

/// The immediate sub folders of `dir`, sorted A to Z (case-insensitive). Does not follow into them.
std::vector<std::string> subfolder_names(const std::filesystem::path& dir);

/// Rename with a few retries (antivirus and indexers briefly lock freshly written folders on Windows).
Status rename_retry(const std::filesystem::path& from, const std::filesystem::path& to);
/// True when both paths are on the same volume/drive (a rename between them is atomic).
bool same_volume(const std::filesystem::path& a, const std::filesystem::path& b);
/// True when `target` is `root` or below it, after lexical normalisation.
bool path_inside(const std::filesystem::path& root, const std::filesystem::path& target);
/// remove_all, ignoring errors; returns false if something is left.
bool remove_all_quiet(const std::filesystem::path& p);

}  // namespace desmm
