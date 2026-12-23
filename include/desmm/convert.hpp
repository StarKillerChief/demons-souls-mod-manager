// SPDX-License-Identifier: MIT
// Conversions done inside Install (docs/compatibility.md section 11): a package Soulbrandt cannot load as it comes, but that says
// exactly which files to make from the player's own game. Nothing of the package is ever run: its patch files and its list are
// read as data, and the result is written to a staging folder that is installed like any other mod.
//   "despatcher"  data.json + diff-match-patch patches (both DeSPatcher layouts), one or more versions to choose from
//   "copy_list"   filelist-*.txt + *.mod files (Unisex Armor Simplified): copies of the player's files under new names
//   "difference"  a difference package (delta.hpp, docs/difference-packages.md)
//   "menu_textures"  a .bat with menu texture templates (Customizable Keyboard and Mouse Icons): the templates are laid over the
//                    player's own menu texture pack. The key icons the script draws one by one are not made.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "desmm/error.hpp"
#include "desmm/progress.hpp"
#include "desmm/zip_reader.hpp"

namespace desmm {

// --- the copy list ---------------------------------------------------------------------------------------------------------

struct CopyStep {
    bool from_package = false;   // true: the package's "<dst>.mod" becomes <dst>; false: the player's <src> is copied to <dst>
    std::string src_rel;         // below the game's USRDIR (from_package: below the list's folder, ending in ".mod")
    std::string dst_rel;         // below the new mod's folder
};

constexpr size_t kCopyListMaxBytes = 32 * 1024;
constexpr size_t kCopyListMaxSteps = 600;

/// Reads the list with strict limits: a line with a backslash changes folder (relative to the one before), "X.mod X" takes the
/// package's file, "A B" copies the player's A to B. Only parts/, param/ and msg/ are reachable, only the game's archive kinds
/// are named, no target twice. Anything else refuses the whole list.
Result<std::vector<CopyStep>> parse_copy_list(const std::string& text);

/// The list file of a package of this kind among `paths` ("" = none): filelist-*.txt whose "X.mod X" lines all have their file.
std::string find_copy_list(const std::vector<std::string>& paths, const std::map<std::string, std::string>& probes);

// --- the menu texture templates --------------------------------------------------------------------------------------------

/// The "MENU BACKUP" folder of a package of this kind among `paths` ("" = none): a .bat, PROGRAM/RESOURCES/TEMPLATES/MENU BACKUP
/// with a "GREY FIX" set and a "GREY FIX + RETICLE" Menu00.
std::string find_menu_templates(const std::vector<std::string>& paths);

// --- a conversion found in an archive --------------------------------------------------------------------------------------

struct ConversionVariant {
    std::string name;      // "warpmod_b_cheat" (the data.json folder), "" for a copy list
    std::string dir;       // that folder inside the archive ("" for the archive's root)
    size_t files = 0;      // files it will make
    uint64_t bytes = 0;    // a rough size
    // data_patch: the patches this version applies: (patch file in the archive, game file it patches, below USRDIR)
    std::vector<std::pair<std::string, std::string>> deltas;
};

struct Conversion {
    std::string kind;      // "" (none) | "despatcher" | "copy_list" | "menu_textures" | "difference" | "data_patch" | "locked_files" (adapt.hpp)
    std::string list_path; // copy_list: the list inside the archive; menu_textures: the MENU BACKUP folder
    std::vector<ConversionVariant> variants;
    std::vector<std::string> outputs;   // the game files it will make, when the package says (menu_textures, difference)
    std::string title;                  // difference: the mod's name
    std::string root;                 // data_patch, locked_files: the folder of the archive with the mod's own game files ("" = its top)
    bool has_root = false;            // the archive has game files of its own to keep beside what is built
    std::vector<std::string> drop;    // locked_files: files below the root that are left out
    std::vector<std::string> notes;   // what is left out or lost, one line each, for BUILT-LOCALLY.txt
};

Conversion find_conversion(const std::vector<std::string>& paths, const std::vector<uint64_t>& sizes, const std::map<std::string, std::string>& probes);

/// Builds one variant into `out` (created, must be empty) from the archive and the player's game. `scratch` holds the few files of
/// the package the build needs and is removed. The game folder is only read. On failure nothing is left in `out`.
Status build_conversion(ZipArchive& archive, const Conversion& conversion, size_t variant, const std::filesystem::path& game_usrdir,
                        const std::filesystem::path& out, const std::filesystem::path& scratch, const std::string& title, const OpContext& ctx = {});

}  // namespace desmm
