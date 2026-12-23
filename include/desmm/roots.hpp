// SPDX-License-Identifier: MIT
// Finding the content root of a mod: the folder that holds what the disc's USRDIR holds (docs/143 section 1).
// The search runs over an abstract folder tree, so it serves both folders on disk and the listing of a zip.
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace desmm {

/// Names of the sub folders of `rel` ("" = the top), in any order; the search sorts them A to Z.
using SubdirsFn = std::function<std::vector<std::string>(const std::string& rel)>;

struct RootSearch {
    /// The content root(s), relative to the top, '/' separated ("" = the top itself). One entry = a clear root.
    /// Several entries at the same depth = several versions of the mod (the "Two versions" case).
    std::vector<std::string> candidates;
    /// No folder holds any of the game's folders: the files are loose.
    bool loose = false;
};

/// Looks up to five folders deep for a `USRDIR` (a `PS3_GAME\USRDIR`, or one in a wrapper or a version's folder),
/// else for the shallowest folder holding one of the game's folders. Folders named as a backup of the game's files
/// ("Original", "Backup", "Vanilla files": is_backup_folder_name) are passed over; the caller says so to the player.
RootSearch find_content_roots(const SubdirsFn& subdirs);

/// Sub folders of a real folder.
SubdirsFn subdirs_on_disk(const std::filesystem::path& top);
/// Sub folders from a list of '/'-separated paths (files and folders; folders are implied by the files).
SubdirsFn subdirs_from_paths(const std::vector<std::string>& paths);

bool is_backup_folder_name(const std::string& name);
/// A short human label for a content root: the path without trailing PS3_GAME / USRDIR parts ("Option A").
/// `fallback` is used when nothing is left ("(whole archive)").
std::string root_label(const std::string& root, const std::string& fallback);

}  // namespace desmm
