// SPDX-License-Identifier: MIT
// Adaptations that need the player's own game to be recognised (docs/compatibility.md sections 12 and 13):
//   "data_patch"    VCDIFF / xdelta3 patches made for a game file (not the program): applied to the player's file, whose
//                   identity every window's checksum proves. Patches of the program are Soulbrandt's to read (docs/143 4g).
//   "locked_files"  files locked for the PS3 (NPD), which Soulbrandt does not read: a copy of the game's own file is left
//                   out (nothing is lost); a file of a known release is left out and the change it goes with is taken back.
// Nothing of a package is run, and nothing is unlocked: a locked file is only compared and left out.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "desmm/convert.hpp"

namespace desmm {

struct GameAdaptation {
    Conversion conversion;                 // kind "" when the package is neither
    std::vector<std::string> unresolved;   // patches made for a file the player's game does not have in that form
};

/// Looks into the archive and the player's game (both only read). `paths` are the archive's files.
Result<GameAdaptation> find_game_adaptation(ZipArchive& archive, const std::vector<std::string>& paths, const std::filesystem::path& game_usrdir);

Status build_data_patch(ZipArchive& archive, const Conversion& conversion, size_t variant, const std::filesystem::path& game_usrdir, const std::filesystem::path& out,
                        const std::string& title, const OpContext& ctx);
Status build_without_locked(ZipArchive& archive, const Conversion& conversion, const std::filesystem::path& game_usrdir, const std::filesystem::path& out,
                            const std::string& title, const OpContext& ctx);

/// The line of Rusted Embers' Nexus script that opens the sixth archstone, commented out in place (same length): the area
/// behind it needs a locked file. False (and `plain` unchanged) unless exactly one open line is there.
bool close_sixth_archstone(std::string& plain);

}  // namespace desmm
