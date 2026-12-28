// SPDX-License-Identifier: MIT
// Compatibility analysis (docs/compatibility.md): what a package is when it is NOT a plain Soulbrandt data mod, why Soulbrandt cannot
// load it, what the player is told, and whether the manager blocks, warns or can convert it.
//
// The analysis is pure: it works on a list of file names (a folder or an archive's table of contents), the contents of a few small
// files read as evidence (data.json, *.ini, patch.yml, PARAM.SFO) and, before anything is downloaded, on the text that Nexus gives
// (name, summary, description, file names). Nothing is executed or extracted by it.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace desmm {

enum class CompatKind {
    DesPatcher,       // DeSPatcher program + data.json + mNN.patch (Better Archstones): Convert
    CopyList,         // a script's list of copies + *.mod files (Unisex Armor Simplified): Convert
    Difference,       // a difference package (delta.hpp): Convert
    MenuTextures,     // a script that lays menu texture templates over the game's pack (keyboard and mouse icons): Convert
    ExternalProgram,  // an installer or tool (.exe, .bat, .msi ...) that has to be run: Block
    ReshadePreset,    // ReShade preset (.ini with Techniques=) or effect files (.fx): needs ReShade, a separate program
    DllInjector,      // ReShade's own DLL or another DLL that pretends to be a Windows library (dxgi.dll ...)
    CheatTable,       // Cheat Engine table / trainer
    UnpackedSource,   // unpacked archives from an editing tool (Yabber), not repacked
    SaveData,         // a PS3 save (PARAM.SFO with CATEGORY SD, PARAM.PFD)
    Ps3Package,       // .pkg / .rap / .rif (console installers and licences)
    Rpcs3Config,      // RPCS3's own settings files
    Rpcs3Patch,       // patch.yml: supported by Soulbrandt 0.2.2 (4c), reported as information
    OtherRegion,      // made for another game version (BLES00932, BCJS30022 ...)
    Ps5Remake,        // for Bluepoint's PS5 remake, not the PS3 game
    DataPatch,        // VCDIFF / xdelta3 patches of game files (adapt.hpp): Convert
    LockedFiles,      // files locked for the PS3 that can be left out (adapt.hpp): Convert
};

enum class CompatAction { Info = 0, Warn = 1, Convert = 2, Block = 3 };   // ordered: a bigger value is a stronger answer
enum class Confidence { Low = 0, Medium = 1, High = 2 };

const char* compat_kind_code(CompatKind k);        // stable JSON values: "despatcher", "external_program", ...
const char* compat_action_code(CompatAction a);    // "info" | "warn" | "convert" | "block"
const char* confidence_code(Confidence c);         // "low" | "medium" | "high"

struct CompatFinding {
    CompatKind kind = CompatKind::ExternalProgram;
    CompatAction action = CompatAction::Warn;
    Confidence confidence = Confidence::Low;
    std::string code;                    // = compat_kind_code(kind)
    std::string reason;                  // English, for logs and the CLI
    std::vector<std::string> evidence;   // paths or values that led here (at most 6)
    std::string message_pt;              // what the player reads: plain PT-BR, short
    std::string button_pt;               // the label of the fix button ("" = none)
    bool needs_external_program = false; // the mod depends on a program or file outside the game and the mod manager
};

struct CompatReport {
    std::vector<CompatFinding> findings;      // strongest first
    bool needs_external_program = false;      // the "Precisa de programa" badge and the "Esconder mods que precisam de programa externo" filter
    bool ps5 = false;                         // a Ps5Remake finding of medium or high confidence (the "Só PS3 / Soulbrandt" filter)
    bool ps5_maybe = false;                   // only a low-confidence hint
    bool convertible = false;                 // a Convert finding: the manager can build it from the player's own game files
    bool has_game_files = false;              // the listing has files laid out like the game's folders (a file-based analysis only)
    CompatAction worst = CompatAction::Info;  // the strongest action over all findings (Info when there are none)
    /// A plain install must not go ahead (Convert or Block): nothing in the package would load as it is.
    bool blocks_install() const { return worst >= CompatAction::Convert; }
    const CompatFinding* find(CompatKind k) const;
    /// The sentence to show first (the strongest finding's PT-BR message); "" when there is none.
    std::string headline_pt() const;
};

struct CompatFile {
    std::string rel;       // '/' separated, original case
    uint64_t size = 0;
};

/// What Nexus (or a catalog) says about a mod or one of its files, for a check before anything is downloaded.
struct CompatMeta {
    std::string name, summary, description, category;
    std::vector<std::string> file_names;   // archive names on the page (or the one file being looked at)
    std::vector<std::string> other_files;  // when it is one file: the others beside it on the page
    bool empty() const { return name.empty() && summary.empty() && description.empty() && category.empty() && file_names.empty(); }
};

struct CompatInput {
    std::vector<CompatFile> files;
    std::map<std::string, std::string> probes;   // rel path -> first bytes of the file, for the paths compat_probe_paths asked for
    CompatMeta meta;                             // optional
    std::string game_title_id = "BLUS30443";     // the version the player has; what "other region" is measured against
};

/// The small files whose contents help (data.json, *.ini, patch.yml, PARAM.SFO...). The caller reads up to compat_probe_limit() bytes of each.
std::vector<std::string> compat_probe_paths(const std::vector<CompatFile>& files);
constexpr size_t compat_probe_limit() { return 128 * 1024; }

CompatReport analyze_compat(const CompatInput& input);
/// A folder on disk (an installed mod, or an extracted package). Reads the probe files itself.
CompatReport analyze_compat_folder(const std::filesystem::path& folder, const CompatMeta* meta = nullptr, const std::string& title_id = "BLUS30443");
/// Only the text Nexus gives: the answers are hints (mostly Low or Medium) that let the catalog badge a mod before the download.
CompatReport analyze_compat_meta(const CompatMeta& meta);

/// Adds the findings of `other` (same kind: the stronger kept) and recomputes the summary flags.
void merge_compat(CompatReport& into, const CompatReport& other);

}  // namespace desmm
