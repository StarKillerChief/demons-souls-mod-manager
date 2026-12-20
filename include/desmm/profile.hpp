// SPDX-License-Identifier: MIT
// A mod profile in me3's format, as Soulbrandt 0.2.2 reads it (Soulbrandt docs/143 section 2c):
// <mods>/soulbrandt.me3 (or the file DES_MODS_PROFILE names). When it is there and can be used, it decides which mods
// are on and their order, and load_order.txt is NOT read. The manager reads it (to show what the game will do and to
// refuse changes that would do nothing); it never writes one. Natives (section 8) are listed for display only; the
// player allows them in the game, and plugins_allowed.txt is never written here.
// Written from the documented rules; the TOML reader takes what a profile needs (no multi-line strings, floats, dates).
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "desmm/load_order.hpp"

namespace desmm {

struct ProfileDep {
    std::string id;
    bool optional = false;
};

struct ProfilePackage {
    std::string id;                 // "" = none given; me3 then names the package by its full path
    std::string key;                // what load_after/load_before name: the id, else the full path
    std::filesystem::path folder;   // resolved (relative paths are against the profile's folder)
    std::string name;               // as the Mods window shows it: the mods folder's folder name, else the id, else the folder's name; "(2)" for repeats
    bool in_mods_dir = false;       // the folder is a direct child of the mods folder
    bool enabled = true;
    std::vector<ProfileDep> load_after, load_before;
};

enum class PluginStatus { NotThere, NotAllowed, Allowed, Changed };
const char* plugin_status_code(PluginStatus s);   // "not_there" | "not_allowed" | "allowed" | "changed"

struct ProfileNative {
    std::string path;               // as written in the profile
    std::filesystem::path file;     // resolved
    std::string file_name;
    PluginStatus status = PluginStatus::NotThere;   // read from the player's plugins_allowed.txt (never written)
    std::string sha256;             // "" when the file is not there
};

struct Profile {
    bool present = false;           // the file exists
    bool usable = false;            // the game uses it (and so ignores load_order.txt)
    std::filesystem::path file;
    std::string why_not;            // present && !usable: plain English reason (the game's log says the same)
    std::string why_code;           // present && !usable: unreadable | not_utf8 | not_toml | version | other_game | no_path | dependency | circle
    std::vector<ProfilePackage> packages;      // me3's load order: the one that loads LATER gives a file
    std::vector<std::string> missing;          // packages whose folder is not there (passed over)
    std::vector<ProfileNative> natives;
    std::vector<std::string> ignored_keys;     // me3 keys for its own games (savefile, mem_patch, ...)

    /// The packages the way the Mods window lists them: the one that gives a file first (the reverse of me3's order),
    /// then the mods folder's other folders, A to Z, off. `folders` = the mods folder's sub folder names, sorted.
    std::vector<OrderEntry> window_order(const std::vector<std::string>& folders) const;
};

/// Reads the profile at `file` (a Profile with present == false when it does not exist). Relative paths are against the
/// profile's own folder, as in me3; `mods_dir` only tells which packages are folders of the mods folder.
/// `plugins_allowed` is the player's allow list (read only).
Profile read_profile(const std::filesystem::path& file, const std::filesystem::path& mods_dir, const std::filesystem::path& plugins_allowed = {});

}  // namespace desmm
