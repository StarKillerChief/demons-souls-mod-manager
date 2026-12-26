// SPDX-License-Identifier: MIT
// The manager's own records: <data>/mods-manager/state.json. Nothing of ours lives inside <mods>, except the mod
// folders and load_order.txt (the game rewrites the order file and keeps only on/off lines).
#pragma once

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "desmm/error.hpp"
#include "desmm/load_order.hpp"

namespace desmm {

struct ModSource {
    std::string kind = "unknown";   // "file" | "github" | "nexus" | "unknown"
    std::string url;                // download URL or page
    std::string repo;               // github: owner/name
    std::string tag;                // github: release tag
    std::string asset;              // github: asset name; file: the file name it came from
    int64_t nexus_mod_id = 0, nexus_file_id = 0;
    // Added with the catalog (fields only ever get added): where in the catalog the mod came from.
    std::string catalog;            // the catalog entry's id ("" = not installed from a catalog)
    std::string variant_id;         // the catalog variant that was chosen ("" = the entry has none)
    std::string extra;              // set when this folder is an optional extra of `catalog`
    std::string asset_pattern;      // the release asset pattern of the choice, to find the same file in a newer release
    std::string locked;             // the SHA-256 it was approved with: only what the list approves next is an update ("" = follows the releases)
    bool certified = false;         // it came from our own list: only our own list may say what comes next
    std::string options;            // generated mods: "fonts=novas" (what the player chose; reused when it is rebuilt)
    std::string arrived;            // a mod tied to its Nexus page later: how it had come, "file" or "folder" ("" = as `kind` says)
};

struct VariantRecord {
    int index = 0;
    std::string path;               // content root inside the archive ("Option A/PS3_GAME/USRDIR")
    std::string label;              // "Option A"
};

struct ModMeta {
    ModSource source;
    std::string version;
    std::string note, color, group;
    std::string ignored_update_version;
    std::string installed_at;                 // YYYYMMDD-HHMMSS (UTC)
    std::string archive_sha256;               // the archive in <manager>/cache/archives, when we kept it
    int variant = -1;                         // the chosen variant, -1 when the archive had only one
    std::vector<VariantRecord> variants;      // all variants of the archive (empty when it had only one)
    bool adapted = false;                     // the manager converted the download so that Soulbrandt can load it
    std::string adapted_for;                  // the Soulbrandt version that conversion was made and tested for ("" = not adapted)
};

struct ManagerState {
    int schema = 1;
    std::map<std::string, ModMeta> mods;                     // by folder name
    std::optional<std::vector<OrderEntry>> pending_order;    // a change queued while the game was running
};

/// A missing file is an empty state; an unreadable one is StateCorrupt (the file is left untouched).
Result<ManagerState> load_state(const std::filesystem::path& file);
/// Temp file plus rename.
Status save_state(const std::filesystem::path& file, const ManagerState& state);

std::string state_to_json(const ManagerState& state);
Result<ManagerState> state_from_json(const std::string& text);

}  // namespace desmm
