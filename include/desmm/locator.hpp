// SPDX-License-Identifier: MIT
// Finds Soulbrandt (the program folder, its data folder and its mods folder) and the manager's own folder.
// Reads only; never starts or touches Soulbrandt.
#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "desmm/error.hpp"

namespace desmm {

struct LocateOptions {
    std::string program_dir;   // folder with Soulbrandt.exe, when the caller knows it
    std::string mods_dir;      // overrides the mods folder (like DES_MODS_DIR)
    std::string data_dir;      // overrides Soulbrandt's data folder (the one holding settings.ini)
    std::string manager_dir;   // overrides the manager's own folder
    std::string game_dir;      // the disc's folder (PS3_GAME / USRDIR), when the caller knows it
    bool use_environment = true;        // read DES_MODS_DIR, DESMM_PROGRAM, DESMM_DATA, DESMM_GAME
    bool probe_running_process = true;  // look at where a running Soulbrandt.exe lives
    bool search_near_executable = true; // look in the folder of this program and a few folders above it
    // The system's user folders (%APPDATA%, %LOCALAPPDATA%); empty: the real ones. Tests give their own.
    std::string roaming_dir;
    std::string local_dir;
};

struct Locations {
    // Soulbrandt's program.
    bool program_found = false;
    std::string program_how;               // "option" | "environment" | "running" | "near-executable" | "none"
    std::filesystem::path program_dir;
    std::filesystem::path exe_path;        // empty when the folder has no program file
    std::string exe_name = "Soulbrandt.exe";
    bool portable = false;                 // portable.txt beside the program
    std::string version;                   // "0.2.0", "0.2.0-dev.14+gabc123", or "" when it cannot be read
    std::string version_how;               // "release-info" | "exe-resource" | ""
    bool mods_supported = false;           // version 0.2.0 or newer (a pre-release of 0.2.0 counts)
    bool version_known = false;
    // Folders.
    std::filesystem::path data_dir;        // holds settings.ini and mods
    std::string data_how;                  // "option" | "beside-mods" | "portable" | "old" (0.1.x folder in use) |
                                           // "one" (%LOCALAPPDATA%\Soulbrandt, 0.2.1 and later)
    std::filesystem::path mods_dir;
    bool mods_dir_overridden = false;
    std::filesystem::path manager_dir;     // <data>/mods-manager
    // Soulbrandt 0.2.2 (docs/143 sections 2c and 8): the me3 mod profile and the player's plugin allow list.
    std::filesystem::path profile_file;    // <mods>/soulbrandt.me3, or the file DES_MODS_PROFILE names when it exists (it may not exist)
    std::filesystem::path plugins_allowed; // <data>/plugins_allowed.txt: the PLAYER's file; the manager only reads it
    // The game's own files (read only; used to tell loose files where they go).
    std::filesystem::path setup_dir;       // Soulbrandt's setup folder, when found
    std::filesystem::path game_usrdir;     // the disc's USRDIR, when found
    std::string game_how;                  // "option" | "environment" | "ready.txt" | ""
};

/// Never fails: missing pieces are reported in the result.
Locations locate(const LocateOptions& options);

/// "0.2.0" -> {0,2,0}; accepts "v0.2.0", "0.2.0-dev.3+gabc", "0.2.0.5". nullopt if it does not start with numbers.
std::optional<std::vector<int>> parse_version_core(const std::string& version);
/// -1, 0, 1 on the numeric core (pre-release tags ignored).
int compare_version_core(const std::string& a, const std::string& b);

/// The disc's USRDIR for a folder given as the game root, PS3_GAME or USRDIR itself ("" when it is not a game).
std::filesystem::path usrdir_of(const std::filesystem::path& folder);

}  // namespace desmm
