// SPDX-License-Identifier: MIT
// The download window's own browser profile: removing it, and telling whether a folder is only a link.
#pragma once

#include <filesystem>

namespace desmm {

/// A symbolic link, junction or other reparse point.
bool is_link(const std::filesystem::path& p);
/// Deletes the profile (a link: the link only). False when something is still in use after `attempts` tries; the
/// folder is then marked, and the window will not open with it until it could be removed.
bool forget_browser_profile(const std::filesystem::path& profile_dir, int attempts = 20);
/// The file that marks a profile still to be removed.
std::filesystem::path profile_marker(const std::filesystem::path& profile_dir);

}  // namespace desmm
