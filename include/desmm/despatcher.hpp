// SPDX-License-Identifier: MIT
// DeSPatcher-style mods ("Better Archstones" on Nexus): a Python/Tk program (DeSPatcher.exe) plus, per variant, a folder with
// data.json and one diff-match-patch text patch per map (mNN.patch). The program reads the player's
// PS3_GAME/USRDIR/script/mNN.luabnd.dcx.sdat, turns each file into a hex string, applies the patch to that string and writes the
// result back (after making a .bak). Evidence for all of this is in docs/compatibility.md section "DeSPatcher".
//
// This module does the same thing without running the program: it reads the patch, checks the player's file is exactly the
// one the patch was made against, applies it, checks the result against the author's SHA-256 and writes it as an ordinary mod
// folder (script/mNN.luabnd.dcx.sdat) that Soulbrandt loads like any other. Nothing is ever written to the game folder, and
// nothing is downloaded: the output is made on the player's PC from the mod's own files and the player's own game.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "desmm/error.hpp"
#include "desmm/progress.hpp"

namespace desmm {

// --- diff-match-patch text patches ---------------------------------------------------------------------------------------

/// One hunk of a diff-match-patch patch ("patch_toText"). Positions are 0-based, in characters (ASCII only here).
struct DmpHunk {
    size_t start1 = 0, len1 = 0, start2 = 0, len2 = 0;
    std::string source;   // what the hunk expects to find: context and deleted text
    std::string result;   // what it leaves: context and inserted text
};

/// Parses the patch text (LF or CRLF lines, "%XX" escapes). Non-ASCII content is refused: DeSPatcher patches are over hex text.
Result<std::vector<DmpHunk>> parse_dmp_patch(const std::string& patch_text);

/// Applies the hunks in order, each at its own position in the text as changed by the earlier hunks, and only where the text is
/// exactly what the hunk expects. The original program also accepts approximate matches; this does not: a file that is not the
/// one the patch was made for is refused. `*failed_hunk` (when given) gets the index of the hunk that did not fit.
Result<std::string> apply_dmp_strict(const std::string& text, const std::vector<DmpHunk>& hunks, size_t* failed_hunk = nullptr);

std::string hex_encode(const std::string& bytes);   // lower case
Result<std::string> hex_decode(const std::string& text);

// --- the package ---------------------------------------------------------------------------------------------------------------

struct DesPatcherTarget {
    int map = 0;                 // 2 for m02 (-1: the second layout, which names files)
    std::string source_sha256;   // second layout: what the player's file must be before patching
    std::string patch_rel;       // "mods/warpmod_a/m02.patch", relative to the package folder; "" when the patch file is missing
    std::string target_rel;      // "script/m02.luabnd.dcx.sdat", below the game's USRDIR
    std::string expected_sha256; // the author's checksum of the result ("" = none given)
};

struct DesPatcherVariant {
    std::string folder_rel;      // "mods/warpmod_a" (relative to the package folder)
    std::string name;            // "warpmod_a"
    std::string description;     // data.json "description" (the author's words)
    std::vector<DesPatcherTarget> targets;   // ordered by map
    std::vector<std::string> notes;          // problems found while reading, in plain English
};

struct DesPatcherPackage {
    std::string root_rel;        // the folder that holds "mods/" ("" = the package folder itself)
    bool program_present = false;   // DeSPatcher.exe is there (never run)
    std::vector<DesPatcherVariant> variants;
};

/// Reads a DeSPatcher package from an extracted folder (looks up to 3 folders deep for `mods/<variant>/data.json`).
Result<DesPatcherPackage> read_despatcher_package(const std::filesystem::path& folder);

/// "script/m02.luabnd.dcx.sdat" for map 2: where the program reads and writes (from its own strings, see the doc).
std::string despatcher_target_rel(int map);

struct ConvertedFile {
    std::string rel;             // written file, relative to the new mod folder
    uint64_t bytes = 0;
    std::string sha256;
    bool checked_against_author = false;   // data.json had a checksum and the result matched it
    bool matches_shipped_copy = false;     // the listed checksum is wrong, but the package ships this very result
};

struct ConvertedVariant {
    std::string variant;
    std::filesystem::path folder;          // the new mod's folder
    std::vector<ConvertedFile> files;
};

struct ConvertOptions {
    std::filesystem::path game_usrdir;     // the player's PS3_GAME/USRDIR: only read
    std::string mod_title = "DeSPatcher mod";
    std::string source_label;              // what the player picked: the archive's name, for the note
    std::string tool_version;              // for the note
};

/// Builds one variant into `out_folder` (created; must not exist or must be empty). The game folder is only read. On any failure
/// `out_folder` is removed again and nothing is left behind.
Result<ConvertedVariant> convert_despatcher_variant(const std::filesystem::path& package_folder, const DesPatcherPackage& package,
                                                    const DesPatcherVariant& variant, const std::filesystem::path& out_folder,
                                                    const ConvertOptions& options, const OpContext& ctx = {});

/// The note file written into every locally built mod (a .txt: the game ignores note files).
inline constexpr const char* kBuiltLocallyNote = "BUILT-LOCALLY.txt";

}  // namespace desmm
