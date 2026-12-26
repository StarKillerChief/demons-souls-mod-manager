// SPDX-License-Identifier: MIT
// Mods that each change part of the SAME file, where the game takes the whole file from the higher mod and the lower
// mod's part is hidden. Soulbrandt 0.2.2 merges params, texts and some equipment pieces itself (docs/143 4d) but not
// texture packs, so two mods that change different textures of menu/menu.tpf.dcx hide each other's. The manager finds
// those cases (merge_plan) and can build one more mod, "Combined mods", with a pack that has both mods' textures
// (merge_apply). That mod is made on this PC from the mods' own files, sits above them in the order, and is never
// shared. Everything else a whole-file overlap hides is reported as "hidden content" with the mods' names.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "desmm/pair.hpp"

namespace desmm {

struct MergeWork;
struct MergeCache;
std::shared_ptr<MergeCache> make_merge_cache();

/// The folder the manager keeps its combined texture packs in (a mod like any other).
inline constexpr const char* kMergedModName = "Combined mods (made by the manager)";
/// The combined mod's folder name, today's or the one older versions used (restore points keep the old one).
inline bool is_merged_mod_name(const std::string& name) { return name == kMergedModName || name == "Merged textures (made by the manager)"; }
/// A file at the top of that folder: what it was built from, so a change in a source mod shows as out of date.
inline constexpr const char* kMergeMarker = "desmm-merged.json";

/// A file two or more mods that are on change, the higher mod's file hiding part of the lower mod's.
struct HiddenContent {
    std::string winner;                  // the mod whose file the game uses
    std::string loser;                   // the mod whose changes are hidden
    std::vector<std::string> paths;      // the files (below the content root, lower case)
    size_t count = 0;                    // how many files in all
    std::vector<std::string> textures;   // for a texture pack: the textures of the loser that the winner's file does not have
    bool combinable = false;             // the manager can build one file with both mods' textures
    bool same_picture = false;           // both mods change these textures: combining cannot keep both
    bool lock_on_mark = false;           // one of them is the lock-on mark
    std::string message;                 // English, one sentence
    std::string message_pt;              // plain PT-BR
};

struct MergeItem {
    std::string path;                    // the pack, lower case ("menu/menu.tpf.dcx")
    std::vector<std::string> mods;       // the mods that change it, highest first
    std::vector<std::vector<std::string>> given;   // per mod (same order): the textures the combined pack takes from it
    std::vector<std::string> clashes;    // textures two mods change: "Name (Mod A over Mod B)"
    bool needed = false;                 // some mod's textures are hidden without the combined pack
    bool combinable = false;
    std::string why_not;                 // when not combinable
};

struct MergeReport {
    bool disc_known = false;             // without the game's own files there is nothing to compare textures with
    std::vector<MergeItem> items;
    std::vector<HiddenContent> hidden;   // overlaps where the loser loses something (combinable or not)
    bool merged_mod_present = false;
    bool merged_mod_on = false;
    bool up_to_date = true;              // the merged mod (if any) matches what the mods have now
    std::vector<std::string> notes;
    PairState pair;                      // Better Archstones + Storm Ruler Anywhere (pair.hpp)
};

struct MergeOutcome {
    enum class Action { Nothing, Built, Removed } action = Action::Nothing;
    std::string mod;                     // the merged mod's folder name
    std::vector<std::string> files;      // the packs it holds
    MergeReport report;                  // the plan it was built from
};

}  // namespace desmm
