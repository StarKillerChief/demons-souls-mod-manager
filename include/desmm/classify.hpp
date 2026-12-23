// SPDX-License-Identifier: MIT
// What a mod folder holds and how the game treats it (Soulbrandt docs/143 sections 1 and 3):
//   - where its content root is (a USRDIR, or the shallowest folder holding one of the game's folders);
//   - whether it only changes how the game looks or sounds (online play stays on) or changes gameplay (offline);
//   - the "needs attention" cases: Fix it, No game files, Two versions, a changed program that the game must read first,
//     Locked sdat/edat, Empty, Too many files;
//   - what Soulbrandt 0.2.2 added (docs/143 sections 4a-4g, 8): program patches and changed programs, native plugins,
//     open-format sound and movies, new worlds.
// Written from the documented rules; no code is shared with the game.
#pragma once

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "desmm/error.hpp"
#include "desmm/util.hpp"

namespace desmm {

enum class Kind { Look, Gameplay };   // Look = online play stays on, Gameplay = the session is offline
const char* kind_label(Kind k);       // "Look only" / "Gameplay"
const char* kind_word(Kind k);        // "look" / "gameplay"  (stable JSON values)

// Program = the mod carries a changed program (EBOOT.BIN, xdelta, bsdiff) that the GAME has not read yet: the player
// presses the game's own Fix it (docs/143 4g). ProgramFailed = the game read it and left soulbrandt_eboot_problem.txt.
enum class Problem { None, Name, TwoVersions, NoGameFiles, FixIt, Program, ProgramFailed, TooManyFiles, Empty, Locked };
const char* problem_label(Problem p);   // "Fix it", "No game files", "Two versions", "Fix it (changes the program)", ...
const char* problem_code(Problem p);    // stable JSON values: "none", "name", "two_versions", "no_game_files", "fix_it", ...
const char* problem_advice(Problem p);

/// The game's top-level folders (below USRDIR).
bool is_game_folder(const std::string& lower_name);
/// A file the game has no use for at all: notes, pictures, and what file managers leave.
bool is_note_file(const std::string& lower_rel);
bool is_junk_file(const std::string& lower_rel, const std::string& lower_name);
/// Gameplay (true) or look-only (false), for a path below the content root.
bool is_gameplay_file(const std::string& rel);
/// A kind of file the game was seen to open only as "<file>.dcx" (where the disc has both, the plain one is never read).
bool opens_only_compressed(const std::string& lower_rel);
/// A changed program: EBOOT.BIN / EBOOT.ELF / EBOOT.SELF, or an xdelta / bsdiff file (docs/143 4g), by lower-case name.
bool is_program_file_name(const std::string& lower_name);
/// A program patch file in RPCS3's format: patch.yml, or a name ending in _patch.yml (docs/143 4c).
bool is_patch_file_name(const std::string& lower_name);
inline constexpr const char* kProgramPatchFile = "soulbrandt_eboot_patch.yml";     // written by the game's Fix it; derived
inline constexpr const char* kProgramProblemFile = "soulbrandt_eboot_problem.txt"; // written by the game's Fix it; derived

/// The game's own files, read from a disc folder (USRDIR). Used to tell which files the game would never open and
/// where loose files go. Optional: without it the rules that need it fall back to what the folder names alone say.
class GameIndex {
public:
    static GameIndex scan(const std::filesystem::path& usrdir);
    static GameIndex from_paths(const std::vector<std::string>& rel_paths);   // '/'-separated, below USRDIR
    bool empty() const { return paths_.empty(); }
    /// Would the game ever open this path (below the content root, any case)?
    bool game_opens(const std::string& rel) const;
    /// The game has exactly this file (any case).
    bool has_path(const std::string& rel) const { return paths_.count(ascii_lower(rel)) != 0; }
    const std::map<std::string, std::vector<std::string>>& by_name() const { return by_name_; }
    /// The disc folder this list was read from ("" for from_paths).
    const std::filesystem::path& root() const { return root_; }

private:
    void add(const std::string& rel);
    std::filesystem::path root_;
    std::map<std::string, std::vector<std::string>> by_name_;   // lower name -> paths in the game's case
    std::set<std::string> paths_, tops_, endings_;              // all lower case
};

struct Move {
    std::string from, to;   // relative to the mod's folder
};

struct ModFile {
    std::string rel;        // below the content root, '/' separated, original case
};

/// Files of a mod that the game would not use although the game could open that name: shown as "not used by the game"
/// with a short reason. Informational: they still count as the mod's files for its kind.
struct UnreadGroup {
    std::string code;       // "backup_copy" | "uncompressed_copy" | "uncompressed_only" | "loose_param" | "other_language"
    std::string reason;     // English, one clause
    std::string reason_pt;  // PT-BR
    size_t count = 0;
    std::vector<std::string> samples;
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
    size_t unread_files = 0;           // files in `files` the game still would not use (backup copies, files it reads in another form)
    std::vector<UnreadGroup> unread;   // by reason; needs the game's file list
    std::vector<std::string> areas;    // top folders touched, sorted; "(top)" for files beside them
    std::vector<std::string> gameplay_samples, unused_samples, locked_samples;
    std::vector<std::string> variants; // content-root candidates (relative to folder) when problem == TwoVersions
    std::vector<Move> moves;           // when problem == FixIt
    /// Files (below the content root) the game never opens because it opens only "<file>.dcx", which the mod does not have.
    /// apply_fix builds those. When every file of the mod is one of them, the problem is FixIt (and `moves` is empty).
    std::vector<std::string> needs_compressed;
    // Soulbrandt 0.2.2 (docs/143 4c, 4g, 8). Paths are relative to the mod's folder.
    std::string program_file;          // the changed program (EBOOT.BIN, xdelta, bsdiff) the mod carries; "" = none
    std::vector<std::string> patch_files;   // RPCS3 patch files, and the game's own soulbrandt_eboot_patch.yml
    bool program_patched = false;      // soulbrandt_eboot_patch.yml is there: the game has read the program (derived file)
    std::string program_problem;       // the first lines of soulbrandt_eboot_problem.txt: why the game could not use the program
    std::vector<std::string> plugins;  // native plugins (.dll / .so) the mod carries, outside the game's folders
    // What the mod brings that Soulbrandt 0.2.2 supports, for display: "program" (changed program), "patches", "plugin",
    // "open_audio" (wav/flac/ogg/opus for music and voices), "open_movie" (webm), "new_world" (areas.toml or a map 9 to 97),
    // "program_unread" (an EBOOT where the game's setup does not look for one).
    std::vector<std::string> features;
    bool has_feature(const std::string& f) const;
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

/// "Fix it": moves a mod's loose files into place (inside the mod's folder) and removes the folders left empty, and
/// makes the compressed ".dcx" of each file in `needs_compressed` (the plain file stays).
Status apply_fix(const ModInfo& mod);

}  // namespace desmm
