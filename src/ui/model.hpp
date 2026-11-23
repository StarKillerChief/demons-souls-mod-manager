// SPDX-License-Identifier: MIT
// What the window shows, as plain data, and the Backend that supplies it. The window never touches the core's types
// directly: the real Backend (backend_core.cpp) maps desmm::Manager onto these structs, and the snapshot Backend
// (backend_fixture.cpp) invents made-up example mods, so every screen can be rendered without any real data.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace desmm::ui {

// --- the library ----------------------------------------------------------------------------------------------------

struct FileRow {
    std::string path;       // below the content root, '/'
    bool lost = false;      // a higher mod gives this file instead
    std::string other;      // lost: the mod that wins it; won: the mod it replaces ("" = nobody else has it)
};

struct ModRow {
    std::string name;                 // the folder name: the mod's identity everywhere
    std::string version;              // "" when unknown
    std::string source;               // "GitHub" | "Nexus" | "Arquivo" | "Pasta" (a hand-placed folder)
    bool on = false;
    bool online = true;               // look-only: online play stays on
    bool queued = false;              // the change waits for the game to close
    std::string update;               // a newer version, "" when none
    bool just_updated = false;
    int lose = 0, win = 0;            // contested files lost / won
    std::string lose_to;              // the first mod that wins one of its files (for "Move above it")
    std::string note, color, group;
    std::string options;              // generated mods: "fonts=novas"
    bool generated = false;           // built on this PC from the player's own game (the PT-BR translation)
    std::string catalog;              // the catalog entry it came from ("" = not from the catalog)
    std::string extra;                // set when this folder is an optional extra of `catalog`
    int variant = -1;                 // the variant in use, -1 when the archive had only one
    std::vector<std::string> variants;   // labels of all variants (empty or one entry: nothing to choose)
    std::string problem;              // "" or a code: fix_it, two_versions, no_game_files, program, locked, empty, ...
    std::string reason;               // plain-language reason (English, from the core) when there is a problem
    bool can_fix = false;             // "Fix it" is available
    size_t files = 0;
    std::vector<std::string> areas;   // the game's folders it changes
    std::vector<FileRow> file_rows;   // the conflict view (conflicting files first, capped)
    size_t files_hidden = 0;          // files left out of file_rows
    uint32_t swatch = 0;              // a flat colour for the list thumbnail (0xRRGGBB)
};

struct LibraryView {
    std::vector<ModRow> mods;         // in load order, the first wins
    bool game_running = false;
    bool any_queued = false;
};

// --- restore points ------------------------------------------------------------------------------------------------

struct RestoreRow {
    std::string id;
    std::string label;                // as stored (English for automatic points)
    std::string reason;               // install | update | uninstall | variant | bisect | restore | manual | fix
    int64_t created_unix = 0;
    bool automatic = true;
    int mods = 0, on = 0;
};

struct DiffRow {
    char sign = '=';                  // '+' comes back, '-' goes away, '~' changes, '=' the same
    std::string name;
    std::string detail_key;           // a string key: "diff.same", "diff.back", "diff.gone", "diff.other_version", "diff.turns_on", "diff.turns_off"
};

// --- setup ---------------------------------------------------------------------------------------------------------

struct SetupInfo {
    bool program_found = false;
    std::string program_dir;
    std::string version;
    bool version_known = false;
    bool mods_supported = false;
    bool portable = false;
    std::string mods_dir;
    size_t mods_present = 0;          // sub folders already in the mods folder
    std::string game_exe;             // "Soulbrandt.exe" path, empty if none
    std::string other_old_version;    // another, older Soulbrandt the search came across ("" = none); the real backend never sets it yet
    bool ptbr_standalone = false;     // the standalone PT-BR translation is installed; the real backend does not detect it yet
    std::string game_dir;             // the disc's USRDIR (from Soulbrandt's setup/ready.txt), "" when not known
};

// --- results --------------------------------------------------------------------------------------------------------

struct ErrorInfo {
    int code = 0;                     // desmm_h ABI code_number
    std::string subject;
    std::string message;              // the core's plain English message
    std::string hint;                 // the core's fix hint
};

struct VariantChoice {
    int index = 0;
    std::string label;
    size_t files = 0;
    uint64_t bytes = 0;
    bool online = true;
};

struct OpResult {
    bool ok = true;
    bool cancelled = false;
    ErrorInfo error;
    std::string name;                 // the mod the operation ended on
    bool enabled = false;             // the mod's on/off after an install
    bool queued = false;              // a change waits for the game to close
    std::string problem;              // after an install: the problem the new folder has ("" = none)
    std::string reason;
    // catalog installs
    std::vector<std::string> names;   // every mod folder touched, in install order
    std::vector<std::string> notes;   // plain-language remarks from the core (e.g. a pinned version that was gone)
    bool needs_variant = false;       // the downloaded file holds several versions: `variants` are the choices
    std::vector<VariantChoice> variants;
    std::vector<std::string> related; // error: names / links the core attached (e.g. the author's page)
};

// --- the catalog ----------------------------------------------------------------------------------------------------

struct CatalogVariantRow {
    std::string id, label, description;
    uint64_t size = 0;
    bool recommended = false;
    bool optional = false;            // an extra
};

struct GenOptionRow {
    std::string id;                   // "fonts"
    std::vector<std::string> choices; // "novas", "original"
    std::string default_choice;
};

struct CatalogRow {
    std::string id, name, author, description, changelog, badge, category, homepage, version, updated, created;
    std::string source;               // "GitHub" | "Nexus" | "Página"
    std::string kind;                 // github | nexus | generated | none
    std::string online;               // look | gameplay | unknown (as the catalog declares it)
    uint64_t size = 0, downloads = 0;
    bool hidden = false, soon = false, installable = false, generated = false;
    std::vector<std::string> requires_ids, requires_names;
    std::vector<CatalogVariantRow> variants;
    std::vector<GenOptionRow> gen_options;
    std::string folder_name;          // what it is called in the mods list once installed
    uint32_t swatch = 0;
};

struct SourceStatusRow {
    std::string url;
    bool ok = false, stale = false;
    size_t entries = 0;
    std::string error;
};

struct CollectionItemRow {
    std::string id, name, version;
    bool on = true;
};

struct CollectionRow {
    std::string id, name, author, description;
    std::vector<CollectionItemRow> items;
    std::string text;                 // the collection as a share file (what plan / install take)
};

struct CatalogView {
    std::vector<CatalogRow> rows;
    std::vector<CollectionRow> collections;
    std::vector<SourceStatusRow> sources;
    std::vector<std::string> warnings;
};

struct CatalogRequest {
    std::string id, variant;
    std::vector<std::string> extras;
    std::map<std::string, std::string> options;
    std::optional<int> archive_variant;
    bool allow_unverified = false;
    bool replace = false;
};

struct UpdateRow {
    std::string name, installed, latest, notes, url, error;
    bool available = false, ignored = false, digest_missing = false;
};

struct SourceCfgRow {
    std::string url;
    bool enabled = true;
};

struct ShareResult {
    std::string code;                 // "" when the list does not fit in a code
    std::string file_text;            // the share file's contents
    int mods = 0;
};

struct PlanRow {
    std::string id, name, state, version, installed_version, note, homepage;
};

struct PlanView {
    std::string name, author;
    std::vector<PlanRow> rows;
    int to_install = 0;
    std::string text;                 // what to hand back to collection_install (the file's text)
};

struct AnalysisResult {
    bool ok = true;
    ErrorInfo error;
    std::string suggested_name;
    std::vector<VariantChoice> variants;
    bool needs_choice = false;
    bool loose = false;
    bool already_installed = false;   // a mod with that folder name exists
};

struct Progress {
    std::string step;                 // resolve | download | verify | snapshot | extract | swap | restore | finish
    double percent = 0;
    uint64_t done = 0, total = 0;
    std::string item;
};
using ProgressFn = std::function<void(const Progress&)>;

struct MetaChange {
    bool has_note = false, has_color = false, has_group = false, has_ignored = false;
    std::string note, color, group, ignored_update;
};

/// All calls block. The window runs them on its worker thread, except game_running() which is cheap.
class Backend {
public:
    virtual ~Backend() = default;

    virtual SetupInfo setup_info() = 0;
    /// The player picked a Soulbrandt folder: re-open on it and report what is there.
    virtual SetupInfo choose_program(const std::string& dir) = 0;
    virtual bool game_running() = 0;
    virtual bool load_library(LibraryView& out, ErrorInfo& err) = 0;

    virtual OpResult set_enabled(const std::string& name, bool on) = 0;
    /// how: 0 up, 1 down, 2 top, 3 bottom, 4 to index `amount`
    virtual OpResult move(const std::string& name, int how, unsigned amount) = 0;
    virtual OpResult set_meta(const std::string& name, const MetaChange& change) = 0;

    virtual AnalysisResult analyze(const std::string& archive_path) = 0;
    /// variant < 0: the archive has nothing to choose.
    virtual OpResult install(const std::string& archive_path, const std::string& name, int variant, bool replace,
                             const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;
    virtual OpResult switch_variant(const std::string& name, int variant, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;
    virtual OpResult uninstall(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;
    virtual OpResult fix(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;
    /// Updates a mod to the latest release of its source (GitHub or the PT-BR build). `allow_unverified`: the author
    /// published no SHA-256 for the file and the player said to go on.
    virtual OpResult update(const std::string& name, bool allow_unverified, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;

    // --- the catalog (Explore), updates, collections ---
    /// Reads the catalog: the network when `network`, else only the saved copies and local files.
    virtual bool catalog_load(bool network, CatalogView& out, ErrorInfo& err) = 0;
    virtual OpResult install_catalog(const CatalogRequest& request, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;
    /// One request per repository; a mod that could not be checked carries `error` and no update.
    virtual bool check_updates(std::vector<UpdateRow>& out, ErrorInfo& err) = 0;
    virtual bool catalog_sources(std::vector<SourceCfgRow>& out, ErrorInfo& err) = 0;
    virtual OpResult set_catalog_sources(const std::vector<SourceCfgRow>& sources) = 0;
    virtual OpResult collection_export(const std::string& name, const std::string& author, ShareResult& out) = 0;
    /// `text` is a share file's contents or a code.
    virtual bool collection_plan(const std::string& text, PlanView& out, ErrorInfo& err) = 0;
    virtual OpResult collection_install(const std::string& text, bool allow_unverified, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;
    virtual OpResult read_text_file(const std::string& path, std::string& out) = 0;
    virtual OpResult write_text_file(const std::string& path, const std::string& text) = 0;
    virtual void open_url(const std::string& url) = 0;

    /// First run: makes the header pictures from the player's own game (nothing when the game folder is not known or
    /// the pictures are there). `made` is how many files were written.
    virtual OpResult prepare_art(const ProgressFn& progress, const std::atomic<bool>* cancel, int* made) = 0;
    /// True when there is a game folder to make the header pictures from and they are not all there yet.
    virtual bool art_needed() = 0;

    virtual bool restore_list(std::vector<RestoreRow>& out, ErrorInfo& err) = 0;
    virtual bool restore_diff(const std::string& id, std::vector<DiffRow>& out, ErrorInfo& err) = 0;
    virtual OpResult restore_create(const std::string& label, const ProgressFn& progress) = 0;
    virtual OpResult restore_apply(const std::string& id, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;

    /// Builds the problem-report .zip at `out_path`. Nothing is sent anywhere.
    virtual OpResult make_report(const std::string& out_path) = 0;
    virtual OpResult launch_game() = 0;
    virtual void open_mods_folder() = 0;
    virtual void open_mod_folder(const std::string& name) = 0;

    /// Where the header paintings live (<data>\mods-manager\art), may not exist.
    virtual std::string art_dir() = 0;
    /// A string for the footer / game pill.
    virtual std::string program_version() = 0;
};

}  // namespace desmm::ui
