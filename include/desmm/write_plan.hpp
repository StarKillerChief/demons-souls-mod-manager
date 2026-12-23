// SPDX-License-Identifier: MIT
// The one check every write of a mod goes through (install, update, collection item, conversion, merge, restore, Fix it),
// whatever the source. The write plan is the folder about to become <mods>/<name>: it may hold only plain files and folders
// with ordinary Windows names, and the place it goes may not be a link or one of the folders no mod may touch.
// What it does not do: prove that a file is harmless, or stop another program running as the same user.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "desmm/error.hpp"

namespace desmm {

struct WriteScope {
    std::filesystem::path mods_dir;
    std::vector<std::filesystem::path> off_limits;   // the manager's data, Soulbrandt, the game, saves: empty entries are ignored
};

/// The 8.3 form Windows gives long names ("PROGRA~1"): in an archive it can only be there to reach another file.
bool is_short_name_form(std::string_view component);

/// A link or junction (any reparse point) at `p` itself.
bool is_reparse_point(const std::filesystem::path& p);

/// Checks a folder about to become <mods>/<name> (`source` empty: only the destination). Nothing is written or changed.
Status check_mod_write(const WriteScope& scope, const std::string& name, const std::filesystem::path& source);

}  // namespace desmm
