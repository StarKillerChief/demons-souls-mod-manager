// SPDX-License-Identifier: MIT
// What a mod folder holds and how the game treats it (Soulbrandt docs/143 sections 1 and 3):
//   - where its content root is (a USRDIR, or the shallowest folder holding one of the game's folders);
//   - whether it only changes how the game looks or sounds (online play stays on) or changes gameplay (offline);
//   - the "needs attention" cases: Fix it, No game files, Two versions, EBOOT, Locked sdat/edat, Empty, Too many files.
// Written from the documented rules; no code is shared with the game.
#pragma once

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "desmm/error.hpp"

namespace desmm {

enum class Kind { Look, Gameplay };   // Look = online play stays on, Gameplay = the session is offline
const char* kind_label(Kind k);       // "Look only" / "Gameplay"
const char* kind_word(Kind k);        // "look" / "gameplay"  (stable JSON values)

enum class Problem { None, Name, TwoVersions, NoGameFiles, FixIt, Program, TooManyFiles, Empty, Locked };
const char* problem_label(Problem p);   // "Fix it", "No game files", "Two versions", "Changes the program", ...
const char* problem_code(Problem p);    // stable JSON values: "none", "name", "two_versions", "no_game_files", "fix_it", ...
const char* problem_advice(Problem p);

/// The game's top-level folders (below USRDIR).
bool is_game_folder(const std::string& lower_name);
/// A file the game has no use for at all: notes, pictures, and what file managers leave.
bool is_note_file(const std::string& lower_rel);
bool is_junk_file(const std::string& lower_rel, const std::string& lower_name);
/// Gameplay (true) or look-only (false), for a path below the content root.
bool is_gameplay_file(const std::string& rel);

/// The game's own files, read from a disc folder (USRDIR). Used to tell which files the game would never open and
/// where loose files go. Optional: without it the rules that need it fall back to what the folder names alone say.
class GameIndex {
public:
    static GameIndex scan(const std::filesystem::path& usrdir);
    static GameIndex from_paths(const std::vector<std::string>& rel_paths);   // '/'-separated, below USRDIR
    bool empty() const { return paths_.empty(); }
    /// Would the game ever open this path (below the content root, any case)?
    bool game_opens(const std::string& rel) const;
    const std::map<std::string, std::vector<std::string>>& by_name() const { return by_name_; }

private:
    void add(const std::string& rel);
    std::map<std::string, std::vector<std::string>> by_name_;   // lower name -> paths in the game's case
    std::set<std::string> paths_, tops_, endings_;              // all lower case
};

struct Move {
    std::string from, to;   // relative to the mod's folder
};

struct ModFile {
    std::string rel;        // below the content root, '/' separated, original case
};

struct ModInfo {
    std::string name;
    std::filesystem::path folder;
    std::filesystem::path root;        // content root; empty when none was found
    std::string root_rel;              // root relative to folder ("" = the folder itself)
    bool enabled = false;
    Kind kind = Kind::Look;
    Problem problem = Problem::None;
    std::string reason;                // plain-language reason for the problem
    size_t files = 0;                  // files the game uses
    size_t unused_files = 0;           // files the game never opens (not counted in `files`)
    std::vector<std::string> areas;    // top folders touched, sorted; "(top)" for files beside them
    std::vector<std::string> gameplay_samples, unused_samples, locked_samples;
    std::vector<std::string> variants; // content-root candidates (relative to folder) when problem == TwoVersions
    std::vector<Move> moves;           // when problem == FixIt
    std::vector<ModFile> file_list;    // filled only with ScanOptions::collect_files
    bool usable() const { return problem == Problem::None; }
    bool online_ok() const { return kind == Kind::Look; }
};

struct ScanOptions {
    const GameIndex* game = nullptr;
    bool collect_files = false;
    size_t max_files = 200000;
};

/// Reads one mod folder.
ModInfo classify_mod(const std::filesystem::path& folder, const ScanOptions& options = {});

/// Moves a FixIt mod's loose files into place (inside the mod's folder) and removes the folders left empty.
Status apply_fix(const ModInfo& mod);

}  // namespace desmm
