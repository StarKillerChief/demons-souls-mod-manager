// SPDX-License-Identifier: MIT
// What the window shows, as plain data, and the Backend that supplies it. The window never touches the core's types
// directly: the real Backend (backend_core.cpp) maps desmm::Manager onto these structs, and the snapshot Backend
// (backend_fixture.cpp) invents made-up example mods, so every screen can be rendered without any real data.
#pragma once

#include "desmm/report_set.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace desmm {
class RequirementQueue;
}

namespace desmm::ui {

// --- compatibility (docs/compatibility.md) ---------------------------------------------------------------------------

/// One thing the analysis found that Soulbrandt cannot load as it is, or that the player should know.
struct CompatNote {
    std::string kind;                 // despatcher | external_program | reshade_preset | ps5_remake | ...
    std::string action;               // info | warn | convert | block
    std::string confidence;           // low | medium | high
    std::string message_pt;           // plain PT-BR, from the analysis
    std::string message_en;           // the analysis's English reason
    std::string button_pt;            // the label of the analysis's fix button ("" = none)
    bool needs_program = false;
};

/// The analysis in the shape the window needs: flags for the filters and badges, notes for the panels.
struct CompatInfo {
    bool analysed = false;
    bool needs_program = false;       // "needs an external program" (filter, badge)
    bool ps5 = false, ps5_maybe = false;
    bool convertible = false;         // a DeSPatcher mod the manager will be able to build (no button yet)
    bool blocks = false;              // a plain install is refused (Convert or Block)
    bool pre_block = false;           // a text-only check that is sure enough to stop BEFORE the download
    std::vector<CompatNote> notes;    // strongest first
    const CompatNote* find(const char* kind) const {
        for (const auto& n : notes)
            if (n.kind == kind) return &n;
        return nullptr;
    }
};

// --- the library ----------------------------------------------------------------------------------------------------

// --- what a mod needs (docs/requirements.md) -------------------------------------------------------------------------

/// One line of "this mod needs others", as the window shows it.
struct ReqItem {
    int64_t mod_id = 0;
    std::string name;
    std::string action;               // install | enable | installed | not_needed | mentioned | external | unavailable
    bool main = false;                // the mod the player chose
    bool likely = false;              // Soulbrandt may already do it: the player chooses
    std::string why;                  // not_needed: "soulbrandt" | "ps3" | "manager"; unavailable: "removed" | "other_game"
    uint64_t size = 0;                // of the download, 0 = not known
    int64_t asked_by = 0;             // external: the mod whose page links it
};
struct ReqPlanUi {
    std::vector<ReqItem> steps;       // in install order: what is needed first, the chosen mod last
    std::vector<ReqItem> others;      // installed already, not needed, only mentioned, from outside Nexus
    bool complete = true;             // false: Nexus could not be asked
};

/// A requirement of an installed mod (ModRow::needs, filled when something is missing).
struct NeedLine {
    int64_t mod_id = 0;
    std::string name;
    std::string state;                // ok | off | missing
};

/// The download queue as the window shows it.
struct QueueLine {
    std::string name;
    bool chosen = false;
    std::string state;                // pending | installing | waiting | variant | done | failed | skipped
    int percent = 0;
    bool downloading = false;
};
struct ErrorInfo {
    int code = 0;                     // desmm_h ABI code_number
    std::string subject;
    std::string message;              // the core's plain English message
    std::string hint;                 // the core's fix hint
    std::string detail_pt;            // a plain PT-BR sentence the core attached (compatibility: code 80)
};

struct QueueUi {
    bool active = false, finished = false, failed = false;
    int done = 0, total = 0, mods = 0;
    std::vector<QueueLine> lines;
    // the file the player is downloading on the website
    std::string file_name, page_url;
    uint64_t size = 0;
    std::string offered;              // a matching file was in Downloads already
    bool mismatch = false;            // a file with that name and another size
    std::string failed_name;
    bool failed_main = false;         // the failed one is the mod the player chose
    ErrorInfo failed_error;           // why, for error_text
    bool failed_final = false;        // the same file would always fail: trying again is not offered
    std::string failed_file;          // its download: "kept" (another try uses it) | "ask" (never works here: delete or keep, the player chooses) | "deleted" | "refetch" (deleted, came damaged) | "theirs" (in the player's Downloads) | "" = none
};

struct FileRow {
    std::string path;       // below the content root, '/'
    bool lost = false;      // a higher mod gives this file instead
    std::string other;      // lost: the mod that wins it; won: the mod it replaces ("" = nobody else has it)
};

/// One remark the check made about a mod (hidden textures, a stale combined pack, files the game never reads).
struct ModHint {
    std::string severity;             // warning | info
    std::string code;                 // conflict.hidden_textures | conflict.hidden_files | merge.stale | mod.unread_files
    std::string text_pt;              // the check's own plain PT-BR sentence
    std::string text_en;
    // a mod above this one covers files or pictures of it: the window words it itself, the names go to the Files tab
    std::string other;                // the mod above ("" = none: the sentence is shown as it is)
    size_t files = 0;
    std::vector<std::string> pictures;
    bool lock_on_mark = false;
};

/// Another installed mod that gets in the way of this one when both are on (incompatible.hpp).
struct ClashRow {
    std::string name, why_pt, why_en;
    std::string above;                // with both on, this one of the two has to be higher in the order ("" = not known)
};

struct ModRow {
    std::string name;                 // the folder name: the mod's identity everywhere
    std::string version;              // "" when unknown
    std::string source;               // "GitHub" | "Nexus" | "Arquivo" | "Pasta" (a hand-placed folder)
    std::string arrived;              // how it came: "app" (this program fetched it) | "file" | "folder" | "" (not known, or made here)
    std::string file_kind;            // of a file: ".zip", ".7z", ".rar"
    bool on = false;
    bool online = true;               // look-only: online play stays on
    bool queued = false;              // the change waits for the game to close
    std::string update;               // a newer version, "" when none
    bool just_updated = false;
    int lose = 0, win = 0;            // contested files lost / won
    int win_mods = 0;                 // how many different mods this one goes in front of (what the list says; "win" counts files)
    std::string lose_to;              // the first mod that wins one of its files (for "Move above it")
    std::string note, color, group;
    std::string options;              // generated mods: "fonts=novas"
    bool generated = false;           // built on this PC from the player's own game (the PT-BR translation)
    bool adapted = false;             // converted by the manager so that Soulbrandt loads it (label "Adaptado pelo Mod Manager")
    /// One of our own mods: also built on the player's PC, but nothing of another author was adapted.
    bool ours() const { return page_url.rfind("https://github.com/StarKillerChief/", 0) == 0; }
    std::string adapted_for;          // the Soulbrandt version it was made and tested for ("" = not adapted)
    std::string catalog;              // the catalog entry it came from ("" = not from the catalog)
    std::string extra;                // set when this folder is an optional extra of `catalog`
    int64_t nexus_file_id = 0;        // a Nexus install: the file this folder came from (0 = not from Nexus)
    int variant = -1;                 // the variant in use, -1 when the archive had only one
    std::vector<std::string> variants;   // labels of all variants (empty or one entry: nothing to choose)
    std::string problem;              // "" or a code: fix_it, two_versions, no_game_files, program, locked, empty, ...
    std::string reason;               // plain-language reason (English, from the core) when there is a problem
    bool can_fix = false;             // "Fix it" is available (loose files). A changed program is fixed by the GAME, never here.
    std::string program_problem;      // program_failed: the game's reason, from soulbrandt_eboot_problem.txt
    std::string reinstall_how;        // "cache" | "github" | "" (the Reinstall button is hidden when empty)
    std::string reinstall_why;        // when empty: generated | no_copy | "" (unknown)
    CompatInfo compat;                // filled for a mod under "Needs attention": why it does not load, from the analysis
    std::vector<std::string> features;   // program, patches, plugin, open_audio, open_movie, new_world, program_unread
    std::vector<std::string> why_offline;   // when the mod keeps the game offline, which kinds of files did it: maps, params, chars, objects, scripts, program, other
    int merged = 0;                   // shared param / text files the game combines instead of picking one
    bool outside = false;             // a profile package whose folder is outside the mods folder
    size_t files = 0;
    std::vector<std::string> areas;   // the game's folders it changes
    std::vector<FileRow> file_rows;   // the conflict view (conflicting files first, capped)
    size_t files_hidden = 0;          // files left out of file_rows
    uint32_t swatch = 0;              // a flat colour for the list thumbnail (0xRRGGBB)
    bool made_by_manager = false;     // the "Combined mods" mod: built here from other mods, pinned above them, no handles
    std::vector<ModHint> hints;       // check remarks about this mod
    std::vector<ClashRow> clash;      // installed mods it gets in the way of, on or off
    int64_t nexus_mod_id = 0;         // its Nexus page (0 = none), for a problem report's link
    std::string page_url;             // its GitHub page ("" = none)
    std::vector<NeedLine> needs;      // set only when one of them is missing or off
    std::string rando_code;           // the Item Randomizer this manager made: its code ("" = any other mod)
    std::vector<std::string> rando_above;   // on the randomizer's row: mods higher in the order that change the same item tables
};

struct PluginRow {
    std::string path;                 // as the profile writes it
    std::string name;                 // the file's name
    std::string status;               // not_there | not_allowed | allowed | changed (read from the player's plugins_allowed.txt)
};

/// The me3 mod profile (docs/143 2c), when there is one. `usable`: the game ignores load_order.txt and the list is read only.
struct ProfileInfo {
    bool present = false;
    bool usable = false;
    std::string file_name;            // "soulbrandt.me3"
    std::string why_code;             // present && !usable: profile.why.<code>
    std::vector<std::string> missing; // package folders the profile names that are not there
    std::vector<PluginRow> plugins;   // [[natives]]
};

/// A mod of load_order.txt whose folder is not there any more (deleted or renamed outside the manager).
struct GoneMod {
    std::string name;
    std::string reinstall_how;        // "cache" | "github" | "" (nothing kept to put back)
};

struct LibraryView {
    std::vector<ModRow> mods;         // in load order, the first wins
    std::vector<GoneMod> gone;
    ProfileInfo profile;
    bool game_running = false;
    bool any_queued = false;
    bool combine_due = false;         // the combined mod has to be made again: settle_order() does it, when the player is done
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

/// One Soulbrandt copy the search came across (the setup screen lists them as options).
struct SetupCopy {
    std::string dir;
    std::string version;
    bool supported = false;           // 0.2.0 or newer: has mods
    bool portable = false;
};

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
    std::vector<SetupCopy> copies;    // every copy found, the chosen one included
};

// --- results --------------------------------------------------------------------------------------------------------

struct VariantChoice {
    int index = 0;
    std::string label;
    size_t files = 0;
    uint64_t bytes = 0;
    bool online = true;
};

struct NexusInstallUi {
    int64_t mod_id = 0;
    std::string mod_name;
    int64_t main_file = 0;
    std::vector<int64_t> extra_files;
    std::vector<std::string> extra_labels;
    bool replace = false;
    std::optional<int> archive_variant;
    bool enable = true;
    bool only_this = false;           // the player chose "only this mod": the queue leaves what it needs alone
    // an update: the installed folders the files replace ("" = a new install) and the version inside the archive before
    std::string main_folder, main_label, variant_label;
    std::vector<std::string> extra_folders;
};

struct OpResult {
    bool ok = true;
    bool cancelled = false;
    ErrorInfo error;
    std::string name;                 // the mod the operation ended on
    bool enabled = false;             // the mod's on/off after an install
    bool queued = false;              // a change waits for the game to close
    bool profile_active = false;      // after an install: a mod profile decides, so the mod was not turned on
    std::string problem;              // after an install: the problem the new folder has ("" = none)
    std::string reason;
    // catalog installs
    std::vector<std::string> names;   // every mod folder touched, in install order
    std::vector<std::string> notes;   // plain-language remarks from the core (e.g. a pinned version that was gone)
    bool needs_variant = false;       // the downloaded file holds several versions: `variants` are the choices
    std::vector<VariantChoice> variants;
    bool can_resume = false;          // with needs_variant: install_choice() goes on with the file that is already here
    std::vector<std::string> related; // error: names / links the core attached (e.g. the author's page)
    std::vector<std::string> warnings;   // what a build tool asked the player to know, plain PT-BR as the tool printed it (shown with the "installed" message)
    std::vector<std::pair<std::string, std::string>> install_notes;   // text key and its {0}: what was left out or will have no effect (same message)
    std::vector<NexusInstallUi> manual;  // Nexus files the API refused: for the download window
};

// --- the catalog ----------------------------------------------------------------------------------------------------

struct CatalogVariantRow {
    std::string id, label, description;
    uint64_t size = 0;
    bool recommended = false;
    bool optional = false;            // an extra
    // Nexus files (a variant is one file of the mod's page):
    int64_t file_id = 0;
    std::string file_name, version;
    bool unsupported = false;         // a part of a split archive: the manager cannot open it
};

struct GenOptionRow {
    std::string id;                   // "fonts"
    std::vector<std::string> choices; // "novas", "original"
    std::string default_choice;
};

struct CatalogRow {
    bool certified = false;   // from our own list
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
    // Nexus rows (id "nexus-<mod id>"):
    int64_t nexus_mod_id = 0;
    int64_t same_as_nexus = 0;        // a catalog row: the Nexus page of the same mod (0 = none)
    std::string thumb_url;            // the picture on Nexus's servers
    std::string thumb;                // the cached file's name (the window loads it by that name); "" = none yet
    bool supports_manager = false;    // the author allows "Mod Manager Download" on the page
    bool detail_loaded = false;       // the description and the files list were fetched
    std::string details;              // the page's long text (plain), shown under "About this mod"
    std::string files_note;           // "" | signin (the files need the key) | error: why the files are not shown
    std::string page_url;

    // Where the row comes from decides how it installs (see install_route in views_catalog.hpp). Only a row that Nexus
    // itself listed (the search, a page opened from the Library) carries the mod's number; a catalog's entry does not,
    // even when its file is downloaded from Nexus.
    bool from_nexus() const { return nexus_mod_id > 0; }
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
    bool with_requirements = true;    // false: "only this mod"
};

struct UpdateRow {
    std::string name, installed, latest, notes, url, error;
    bool available = false, ignored = false, digest_missing = false;
    bool nexus = false;               // the mod comes from Nexus (the update goes through its page for a free account)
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
    bool mine = false;                // the player made this very code here (or has made it before)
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
    CompatInfo compat;                // what Soulbrandt cannot load in this package
};

// --- Nexus Mods -----------------------------------------------------------------------------------------------------------

struct NexusAccount {
    bool signed_in = false;
    bool user_known = false;          // the key was checked this session (name and Premium are shown)
    std::string name;
    bool premium = false, supporter = false;
    bool sso_available = false;       // signing in through the website is on (Nexus issued a client id)
    bool handler_supported = false;   // this system can register the nxm:// handler
    bool handler_registered = false;  // some program handles nxm:// for this Windows user
    bool handler_ours = false;        // ... and it is this one
    std::string handler_other;        // when another program has it: its command line (the window shows a friendly name)
    int hourly_remaining = -1, hourly_limit = -1;
};

struct NexusQuery {
    std::string text;
    std::string sort = "popular";     // popular | recent | updated (the window's names)
    int page = 1;
};

struct NexusPage {
    std::vector<CatalogRow> rows;
    int page = 1;
    int64_t total = 0;
    bool stale = false;               // Nexus could not be reached: saved answers
};

/// One picture or video of a mod's page (desmm/media.hpp), with the names of the cached pictures once they are here.
struct MediaRow {
    bool video = false;
    std::string thumb_url, full_url, title, video_id;
    std::string thumb, full;          // cached file names; "" = not yet
};

struct NexusDetail {
    CatalogRow row;                   // the same row with the description and, when signed in, the files as variants
};

/// A file found in a folder (the Downloads list of "Install from this computer").
struct LocalFile {
    std::string path;
    std::string name;
    uint64_t size = 0;
    int64_t modified_unix = 0;
};

/// The sub-folders of one folder (the in-app folder picker). `path` "" = the drives / roots.
struct FolderListing {
    std::string path;
    std::string parent;                 // "" when there is none (then "up" goes to the drives)
    std::vector<std::string> names;     // sub-folder names, sorted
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

// --- the item randomizer ---------------------------------------------------------------------------------------------

struct RandoInfo {
    bool installed = false;
    bool foreign = false;             // a folder with its name that the manager did not make
    std::string code;                 // the installed one's
};
struct RandoRow {
    std::string kind;                 // key | map | enemy | boss | shop | start
    std::string item, before, where;  // where: stages; for "start" the class number
};

/// All calls block. The window runs them on its worker thread, except game_running() which is cheap.
/// A download link nobody asked for, described for the question "install this?".
struct NxmPreview {
    std::string mod_name, file_name, version;
    std::string replaces;   // the installed mod it overwrites ("" = none)
};

class Backend {
public:
    virtual ~Backend() = default;

    virtual SetupInfo setup_info() = 0;
    /// The player picked a Soulbrandt folder: re-open on it and report what is there.
    virtual SetupInfo choose_program(const std::string& dir) = 0;
    virtual bool game_running() = 0;
    virtual bool load_library(LibraryView& out, ErrorInfo& err) = 0;
    /// Changes when a folder of the mods folder or load_order.txt does; cheap (no mod is read). "" = cannot tell.
    virtual std::string library_stamp() { return {}; }
    /// Takes the mods of LibraryView::gone out of the order for good.
    virtual void forget_missing() {}
    /// The download of the installation that failed: still here for another try, and deleting it.
    virtual bool failed_file_kept() { return false; }
    virtual void discard_failed_file() {}
    /// Moves it to the player's Downloads folder, named after the mod when it has no name of its own. The new name; empty = it could not be done.
    virtual std::string keep_failed_file(const std::string& mod_name) { (void)mod_name; return {}; }
    /// The translation's movie subtitles, when they are missing (docs: Manager::complete_movie_subtitles). True = put in now.
    virtual bool complete_movie_subtitles() { return false; }

    virtual OpResult set_enabled(const std::string& name, bool on) = 0;
    /// how: 0 up, 1 down, 2 top, 3 bottom, 4 to index `amount`
    virtual OpResult move(const std::string& name, int how, unsigned amount) = 0;
    /// The slow part of a new order or an on / off: makes the combined mod again. Cancelled when the player goes on changing things.
    virtual OpResult settle_order(const std::atomic<bool>* cancel) { (void)cancel; return {}; }
    virtual OpResult set_meta(const std::string& name, const MetaChange& change) = 0;

    virtual AnalysisResult analyze(const std::string& archive_path) = 0;
    /// variant < 0: the archive has nothing to choose.
    virtual OpResult install(const std::string& archive_path, const std::string& name, int variant, bool replace,
                             const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;
    virtual OpResult switch_variant(const std::string& name, int variant, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;
    virtual OpResult uninstall(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;
    virtual OpResult fix(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;
    /// The same version again, from the archive the manager kept, else from the same release (ModRow::reinstall_how says which).
    virtual OpResult reinstall(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;
    /// Updates a mod to the latest release of its source (GitHub or the PT-BR build). `allow_unverified`: the author
    /// published no SHA-256 for the file and the player said to go on.
    virtual OpResult update(const std::string& name, bool allow_unverified, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;

    // --- the catalog (Explore), updates, collections ---
    /// Reads the catalog: the network when `network`, else only the saved copies and local files.
    virtual bool catalog_load(bool network, CatalogView& out, ErrorInfo& err) = 0;
    virtual OpResult install_catalog(const CatalogRequest& request, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;
    /// One request per repository; a mod that could not be checked carries `error` and no update.
    /// `include_nexus`: also ask Nexus about the mods installed from it (the player pressed "Check for updates").
    // --- the item randomizer (a backend without a game has none) ---
    virtual RandoInfo randomizer_info() { return {}; }
    /// Builds it from the player's game; `notes` of the result: other mods that change the same item tables.
    virtual OpResult randomizer_apply(const std::string& code, const ProgressFn& progress, const std::atomic<bool>* cancel) {
        (void)code, (void)progress, (void)cancel;
        return {};
    }
    virtual bool randomizer_spoiler(std::vector<RandoRow>& out, ErrorInfo& err) { (void)out, (void)err; return false; }
    virtual bool check_updates(std::vector<UpdateRow>& out, ErrorInfo& err, bool include_nexus) = 0;
    virtual bool catalog_sources(std::vector<SourceCfgRow>& out, ErrorInfo& err) = 0;
    virtual OpResult set_catalog_sources(const std::vector<SourceCfgRow>& sources) = 0;
    virtual OpResult collection_export(const std::string& name, const std::string& author, ShareResult& out) = 0;
    /// `text` is a share file's contents or a code.
    virtual bool collection_plan(const std::string& text, PlanView& out, ErrorInfo& err) = 0;
    /// `defer_nexus`: the Nexus mods come back in `manual` instead of being installed, for the queue that also fetches what they need.
    virtual OpResult collection_install(const std::string& text, bool allow_unverified, bool defer_nexus, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;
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
    virtual OpResult restore_delete(const std::vector<std::string>& ids) = 0;
    virtual OpResult restore_apply(const std::string& id, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;

    /// Builds the problem-report .zip at `out_path`. Nothing is sent anywhere.
    /// The current mod set for a problem report (nothing is saved as a collection).
    virtual bool report_set(ReportSet&) { return false; }
    /// A collection the player installed or saved: a report names it while it still matches what is on.
    virtual void remember_collection(const std::string&) {}
    virtual OpResult make_report(const std::string& out_path, const std::string& mods_in_use = {}) = 0;
    virtual OpResult launch_game() = 0;
    /// The .zip / .7z / .rar / .bmod files in the user's Downloads folder changed in the last `days` days, newest first (names, sizes and dates only: nothing is opened).
    virtual std::vector<LocalFile> list_downloads(int days) = 0;
    virtual std::string downloads_dir() = 0;
    virtual FolderListing list_folder(const std::string& path) = 0;
    virtual void reveal_in_folder(const std::string& path) = 0;
    virtual void open_mods_folder() = 0;
    virtual void open_mod_folder(const std::string& name) = 0;

    // --- Nexus Mods (docs/nexus.md) ---
    virtual NexusAccount nexus_account() = 0;                                       // no network
    virtual OpResult nexus_refresh_account(NexusAccount& out) = 0;                  // checks the saved key
    virtual OpResult nexus_sign_in(const std::string& key, NexusAccount& out) = 0;
    virtual OpResult nexus_sign_in_sso(const std::atomic<bool>* cancel, NexusAccount& out) = 0;
    virtual OpResult nexus_sign_out(NexusAccount& out) = 0;
    /// Turns the nxm:// handler on (this program) or off (only when it is ours). Reversible.
    virtual OpResult nexus_set_handler(bool on, NexusAccount& out) = 0;
    virtual bool nexus_search(const NexusQuery& query, NexusPage& out, ErrorInfo& err) = 0;
    virtual bool nexus_detail(int64_t mod_id, NexusDetail& out, ErrorInfo& err) = 0;
    /// Downloads one picture into the cache; returns its file name there ("" = none).
    virtual std::string nexus_thumb(const std::string& url) = 0;
    virtual std::string thumb_dir() = 0;
    /// The pictures and videos of a mod's page: a Nexus mod (nexus_id > 0) or a GitHub repository's README. False = could not be read.
    /// Fills in what the mod's GitHub page says (version, size, downloads, date, long text). Uses the network.
    virtual bool github_page(const std::string& catalog_id, CatalogRow& row) = 0;
    virtual bool mod_media(int64_t nexus_id, const std::string& github_repo, std::vector<MediaRow>& out) = 0;
    virtual OpResult install_nexus(const NexusInstallUi& request, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;
    /// What this Nexus mod needs before it works. Does network calls. False when it cannot be told.
    virtual bool requirement_plan(int64_t /*mod_id*/, ReqPlanUi&) { return false; }
    /// What the Nexus mods a collection would install need. `main` marks the collection's own mods. False: nothing to say.
    virtual bool collection_requirements(const std::string& /*text*/, ReqPlanUi&) { return false; }
    /// The download queue now (cheap, no network). `waiting_only` is a hint for the made-up backend. False: no queue.
    virtual bool queue_ui(QueueUi&) { return false; }
    /// The nxm:// link of the website's download button.
    virtual OpResult install_nexus_link(const std::string& link, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;
    /// Goes on with the last install that answered needs_variant and can_resume, with the version chosen.
    virtual OpResult install_choice(int variant, const ProgressFn& progress, const std::atomic<bool>* cancel) = 0;
    /// The player gave up that install: its downloaded file is deleted (only ever one in the manager's own cache).
    virtual bool discard_download() = 0;
    /// What that link would install, to ask the player first. Changes nothing.
    virtual OpResult nexus_link_preview(const std::string& link, NxmPreview& out) = 0;
    /// Links a mod installed from a file to its Nexus page (`page` is the address or the number).
    virtual OpResult nexus_link_mod(const std::string& name, const std::string& page) = 0;
    /// The mod number the file's name hints at (0 = none).
    virtual int64_t nexus_guess(const std::string& name) = 0;
    /// Links another copy of the program handed over (the nxm:// handler), oldest first.
    virtual std::vector<std::string> take_nxm_links() = 0;

    // --- files Nexus refuses (a free account): the download queue behind the Nexus window (docs/requirements.md) ---
    virtual RequirementQueue* manual_queue() { return nullptr; }   // null = only the "open the page" message
    virtual std::string manual_dir() { return {}; }                // the manager's folder (received files, browser profile)
    virtual OpResult queue_manual(const std::vector<NexusInstallUi>&, const std::string& /*collection*/, const ProgressFn&, const std::atomic<bool>*) { return {}; }
    virtual void log_line(const std::string&) {}

    /// Where the header paintings live (<data>\mods-manager\art), may not exist.
    virtual std::string art_dir() = 0;
    /// A string for the footer / game pill.
    virtual std::string program_version() = 0;
};

}  // namespace desmm::ui
