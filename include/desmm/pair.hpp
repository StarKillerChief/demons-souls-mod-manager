// SPDX-License-Identifier: MIT
// Built-in compatibility of Better Archstones (Nexus 32) with Storm Ruler Anywhere (Nexus 44), docs/compatibility.md section 12.
// Both change the same map script archives. Storm Ruler Anywhere is Better Archstones' "warpmod_b_cheat" plus the Storm Ruler
// lines, so the manager can put only those lines into the Better Archstones version the player chose. Only releases whose files
// are known by checksum are combined; anything else stays an ordinary conflict.
#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

#include "desmm/error.hpp"

namespace desmm {

/// The after-the-fact note shown on both mods (UTF-8).
inline constexpr const char* kPairNotePt = "Better Archstones e Storm Ruler Anywhere mexem nos mesmos arquivos. O Mod Manager j\xC3\xA1 deixou os dois compat\xC3\xADveis.";
inline constexpr const char* kPairNoteEn = "Better Archstones and Storm Ruler Anywhere change the same files. The Mod Manager made them work together.";

using FileSums = std::map<std::string, std::string>;   // path below the content root -> SHA-256

struct PairRecipe {
    std::map<std::string, FileSums> archstones;   // Better Archstones, by version name
    FileSums ruler;                               // Storm Ruler Anywhere: its script archives
    std::map<std::string, std::string> base_version;   // per mergeable version: the version of the same download the ruler lines are read against
    std::set<std::string> keeps_unlocks;                // versions that already give the unlocks: nothing is dropped
    std::set<std::string> authors_own;            // versions for which the ruler mod's own files already are the combination
    std::set<std::string> mergeable;              // versions that get only the ruler's added lines
    std::set<std::string> unlock_files;           // ruler files that also unlock things: combined for a mergeable version even alone
    std::set<std::string> unlock_lines;           // those lines, trimmed: never carried into a mergeable version
};
const PairRecipe& builtin_pair_recipe();

/// What a combination did or why it did not: filled by the merge plan.
struct PairState {
    std::string archstones, ruler;   // the mods' folder names ("" = the pair is not there)
    std::string version;             // the Better Archstones version
    std::string state;               // "" | "combined" | "cannot"
    std::string why;                 // cannot: "version" (cannot be merged) | "no_copy" (its download is gone) | "game" (a disc file is missing)
    std::vector<std::string> files;  // combined: the files the combined mod holds
};

// --- the pieces, separately testable ---------------------------------------------------------------------------------

/// `ours` plus the blocks of lines that `theirs` adds to `base`. Replaced and removed lines of `theirs` are left alone, and so is
/// every added line in `drop` (compared trimmed). Lines are compared ignoring trailing blanks. Fails when a block cannot be placed.
Result<std::string> merge_added_lines(const std::string& base, const std::string& ours, const std::string& theirs, const std::set<std::string>& drop);

struct Bnd3File {
    std::string name;
    std::string data;
};
Result<std::vector<Bnd3File>> bnd3_read(const std::string& bytes);
/// The same archive with other contents for its entries (same names, same order, 16-byte alignment).
Result<std::string> bnd3_replace(const std::string& bytes, const std::vector<Bnd3File>& files);

/// The combined script archive (DCX in, DCX EDGE out). `script_bases` gives the base of an entry by name; an entry not in it uses
/// the entry of `base_archive`.
Result<std::string> combine_script_archive(const std::string& base_archive, const std::string& ours_archive, const std::string& ruler_archive,
                                           const std::map<std::string, std::string>& script_bases, const std::set<std::string>& drop);

}  // namespace desmm
