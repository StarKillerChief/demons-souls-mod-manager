// SPDX-License-Identifier: MIT
// The manager: one object that owns no global state. Everything the UI, the CLI and a future in-game window do goes
// through it. The mods folder is the whole contract with Soulbrandt (docs/143 section 2a): installing is unpacking
// into a new folder, updating is replacing that folder, rolling back is putting the old folder back, and the order
// and on/off live in load_order.txt. Our own records live in <data>/mods-manager, never inside <mods>.
//
// Thread safety: every public call takes the manager's lock; cancel through OpContext::cancel from any thread.
#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "desmm/catalog.hpp"
#include "desmm/classify.hpp"
#include "desmm/write_plan.hpp"
#include "desmm/compat.hpp"
#include "desmm/convert.hpp"
#include "desmm/despatcher.hpp"
#include "desmm/collection.hpp"
#include "desmm/conflicts.hpp"
#include "desmm/media.hpp"
#include "desmm/merge.hpp"
#include "desmm/download.hpp"
#include "desmm/error.hpp"
#include "desmm/file_safety.hpp"
#include "desmm/http.hpp"
#include "desmm/load_order.hpp"
#include "desmm/locator.hpp"
#include "desmm/nexus.hpp"
#include "desmm/process_lock.hpp"
#include "desmm/profile.hpp"
#include "desmm/randomizer.hpp"
#include "desmm/progress.hpp"
#include "desmm/requirements.hpp"
#include "desmm/restore.hpp"
#include "desmm/runner.hpp"
#include "desmm/sources.hpp"
#include "desmm/state.hpp"
#include "desmm/zip_reader.hpp"

namespace desmm {

struct NexusOAuthLogin;

struct ManagerOptions {
    LocateOptions locate;
    IHttpClient* http = nullptr;            // not owned; null = the platform client, created when first needed
    IReleaseResolver* releases = nullptr;   // not owned; null = GitHub over `http`
    IProcessRunner* runner = nullptr;       // not owned; null = the platform runner (only the PT-BR build tool is ever run)
    bool builtin_catalog = true;            // the index the program carries (the PT-BR translation)
    bool ask_antivirus = true;              // every file of a mod is shown to the antivirus of this PC before it is installed (AMSI)
    VirusScan virus_scan;                   // tests: answers in its place
    std::string official_catalog;           // our own list, read from GitHub: new mods appear without a new version of this program ("" = off)
    std::vector<std::string> default_catalog_urls;   // catalogs used when the player has not set any (none are shipped yet)
    INexusSource* nexus = nullptr;          // not owned; null = the real NexusClient over `http`
    IKeyStore* nexus_keys = nullptr;        // not owned; null = the key encrypted with Windows DPAPI in <manager>/nexus.key
    NexusOAuthConfig nexus_oauth;           // signing in through the website; off while there is no client id
    IKeyStore* nexus_sessions = nullptr;    // not owned; null = the session encrypted like the key, in <manager>/nexus.session
    std::function<void(int ms)> nexus_sleep;                  // tests: record the pauses instead of sleeping
    bool nexus_cache = true;                // saved Nexus answers on disk (<manager>/cache/nexus)
    std::function<int64_t()> clock;         // unix seconds; null = the system clock
    std::function<bool()> game_running;     // null = look for Soulbrandt.exe's process (and whose folders it uses)
    /// Test seam: the program paths of the running Soulbrandt processes ("" = the path cannot be read); null = ask the system.
    std::function<std::vector<std::string>()> game_processes;
    ZipLimits zip_limits;
    UrlPolicy url_policy;
    int download_attempts = 3;
    int download_retry_ms = 1000;
    RestoreLimits restore_limits;
    int trash_days = 7;
    std::string app_version = "0.1.3";
    bool apply_pending_on_open = true;
    int lock_wait_ms = 30000;               // how long a change waits for another process (UI / CLI) to finish its own
    /// Test seam: the built-in Better Archstones + Storm Ruler Anywhere recipe when null (pair.hpp).
    std::shared_ptr<const PairRecipe> pair_recipe;
    /// Test seam: called at named points of risky operations ("swap"); returning true makes that step fail.
    std::function<bool(const std::string& point)> fault;
};

// --- views ---------------------------------------------------------------------------------------------------------

struct ModView {
    ModInfo info;                 // what the folder holds and how the game treats it (info.enabled is the effective value)
    ModMeta meta;                 // our records (source "unknown" for a hand-placed mod)
    bool adopted = false;         // no record yet: a hand-placed mod, treated as source "unknown"
    size_t position = 0;          // index in the effective order
    bool file_enabled = false;    // what load_order.txt says now
    bool queued = false;          // a change waits for the game to close (effective differs from the file)
    bool from_profile = false;    // the mod profile (soulbrandt.me3) decides on/off and the order, not load_order.txt
    bool outside_mods = false;    // a profile package whose folder is not in the mods folder: shown, but not ours to install or remove
    bool adapted = false;         // = meta.adapted: the manager converted the download
    std::string adapted_for;      // = meta.adapted_for: the Soulbrandt version it was made and tested for
};

struct OrderView {
    std::vector<OrderEntry> file;         // load_order.txt, resolved against the folders
    std::optional<std::vector<OrderEntry>> pending;   // queued while the game ran
    std::vector<OrderEntry> effective;    // pending if any, else file
    std::vector<std::string> dropped;     // names in the file with no folder
    std::vector<std::string> duplicates;  // names listed twice in the file
    // Soulbrandt 0.2.2 (docs/143 section 2c): with a usable mod profile the game does not read load_order.txt at all.
    // `file` / `effective` stay what load_order.txt says (it is kept up to date for the day the profile goes away);
    // `profile_effective` is what the game will do, in the Mods window's order.
    Profile profile;
    std::optional<std::vector<OrderEntry>> profile_effective;
    std::map<std::string, std::filesystem::path> profile_folders;   // package name -> folder, for packages outside the mods folder
};

struct ArchiveVariant {
    int index = 0;
    std::string path;       // content root inside the archive
    std::string label;      // "Option A"
    size_t files = 0;       // files the game would use
    size_t extras = 0;      // program, patch and plugin files (docs/143 4c, 4g, 8): not the game's files, but gameplay
    uint64_t bytes = 0;
    Kind kind = Kind::Look; // from the file names alone
};

/// A folder of the package that holds game files and is not installed. Never dropped without saying so.
struct LeftOut {
    std::string folder;    // inside the archive, '/' separated
    std::string reason;    // "backup" (a copy of the game's own files) | "not_in_version" (not part of any version on offer)
    size_t files = 0;
};

/// Gray outline removal (Nexus 8): tried in game on Soulbrandt 0.2.2 with no visible difference. Said, never blocked.
bool no_visible_difference(const ModMeta& meta);
inline constexpr const char* kNoDifferenceEn = "No visible difference was seen on Soulbrandt 0.2.2 in the screens we compared.";
inline constexpr const char* kNoDifferencePt = "N\xC3\xA3o vimos diferen\xC3\xA7" "a vis\xC3\xADvel no Soulbrandt 0.2.2 nas telas que comparamos.";

/// Something about an install the player should read. `code` also names the window's text ("note.<code>"), with `list` as {0}.
struct InstallNote {
    std::string code;
    std::string list;      // names (folders or files), ", " separated; may be empty
    std::string en, pt;
};

struct ArchiveAnalysis {
    std::vector<LeftOut> left_out;
    std::string archive;           // the file name
    std::string suggested_name;    // folder name for the mod
    std::vector<ArchiveVariant> variants;   // one entry when there is nothing to choose
    bool needs_choice = false;     // more than one: "Two versions"
    bool loose = false;            // no game folders in it: the files are loose (it will land under Needs attention)
    size_t files = 0;
    uint64_t bytes = 0;
    CompatReport compat;           // what Soulbrandt cannot load in this package and what to tell the player (docs/compatibility.md)
    Conversion conversion;         // kind != "": Install builds the mod from the player's own game; `variants` are then its versions
};

struct InstallRequest {
    std::filesystem::path archive;
    std::string name;                 // folder name; empty = from the archive's file name
    std::optional<int> variant;       // required when the archive has several
    std::string variant_name;         // or its label (used when `variant` is not set): an update or a collection keeps the choice by name
    bool enable = false;              // a mod from a file lands off; a catalog's lands on
    bool replace = false;             // the mod exists: replace it (an update)
    bool allow_incompatible = false;  // install a package the compatibility analysis would block (the player insisted)
    ModSource source;                 // recorded as is (kind "file" when empty)
    std::string version;
    std::string reason;               // restore point reason override ("update"); default install / update
    std::filesystem::path staged_folder;   // instead of an archive: a folder already built on this PC (same volume as the mods folder); it is moved into place
    bool adapted = false;                  // the folder is a conversion made by the manager (recorded with kAdaptedFor)
    bool new_at_top = false;               // a mod that was not installed goes to the top of the order, not the bottom
};

/// The Soulbrandt version the manager's conversions are made and tested for.
inline constexpr const char* kAdaptedFor = "0.2.2";

struct InstallOutcome {
    enum class Status { Installed, NeedsVariant } status = Status::Installed;
    std::string name;
    bool replaced = false;
    bool enabled = false;            // the mod's on/off after the install (as the game will see it)
    bool order_queued = false;       // the order change waits for the game to close
    bool profile_active = false;     // a mod profile decides what is on, so installing does not turn the mod on
    std::string restore_id;
    ModInfo info;                    // the installed folder, classified
    ArchiveAnalysis analysis;        // always filled; for NeedsVariant it lists the choices
    std::optional<InstallRequest> resume;   // for NeedsVariant: set `variant` and give it to install_archive; nothing is downloaded again
    std::vector<std::string> warnings;   // what a build tool asked the player to know ("AVISO"/"ATENCAO" lines), as it printed them
    std::vector<InstallNote> notes;      // what was left out, what will have no effect
};

/// Builds a mod from a DeSPatcher-style package and the player's own game files, then installs it (docs/compatibility.md section 5).
struct ConvertRequest {
    std::filesystem::path package;    // the downloaded archive, or a folder it was unpacked into
    std::string variant;              // the variant to build (a data.json folder's name); empty = all of them
    std::string name;                 // base folder name; the variant is appended ("Better Archstones - warpmod_a"); empty = from the package
    bool enable = false;
    bool replace = false;
    std::filesystem::path game_usrdir;   // empty = the one Soulbrandt's setup found
    std::filesystem::path out_dir;       // when set: only build, into <out_dir>/<name - variant>, and install nothing (a dry run)
};
struct ConvertOutcome {
    std::vector<InstallOutcome> installed;   // one per built variant
    std::vector<ConvertedVariant> built;     // what was written (files, checksums)
    std::vector<std::string> notes;
};

/// Makes one of the manager's own mods (recipes.hpp) from the player's game files and installs it.
struct RecipeRequest {
    std::string id;
    bool enable = false;
    bool replace = false;
    std::filesystem::path game_usrdir;   // empty = the one Soulbrandt's setup found
    std::filesystem::path out_dir;       // when set: only build, into <out_dir>/<the recipe's name>, and install nothing
};

struct GithubInstallRequest {
    std::string repo;                // owner/name
    std::string tag;                 // empty = the latest release
    std::string asset;               // empty = the release's only .zip
    std::string name;
    std::optional<int> variant;
    bool enable = true;              // a catalog's mod lands on
    bool replace = false;
    bool allow_unverified = false;   // accept an asset the API gave no digest for
    std::string sha256;              // the only file accepted, whatever GitHub says about it ("" = the digest GitHub gives)
    std::string same_as;             // putting a mod back: the SHA-256 of the file it was installed from. Checked like sha256, never recorded as a lock
    // Recorded with the mod when it comes from the catalog (see ModSource):
    std::string catalog_id, variant_id, extra_id, asset_pattern;
    bool certified = false;
};

/// Whether a mod can be installed again as it is, and from where (the Library's "Reinstall" button).
struct ReinstallPlan {
    bool possible = false;
    std::string how;      // "cache" (the archive the manager kept) | "github" (downloaded again from the same release) | "" (not possible)
    std::string why;      // not possible: "generated" (built from the player's game) | "no_copy" (no kept copy and no release to download) | "not_found"
};

struct MetaPatch {
    std::optional<std::string> note, color, group, ignored_update_version;
};

// --- catalog, updates, collections ----------------------------------------------------------------------------------------

struct CatalogInstallRequest {
    std::string id;                       // the catalog entry
    std::string variant;                  // the main variant ("" = the author's recommended one, or the only one)
    std::vector<std::string> extras;      // optional extras to install as well
    std::map<std::string, std::string> options;   // generated mods: {"fonts": "novas"}
    std::string tag;                      // a pinned release ("" = the latest)
    std::optional<int> archive_variant;   // when the downloaded archive itself holds several versions
    bool enable = true;
    bool replace = false;
    bool allow_unverified = false;       // the author published no SHA-256 for the file and the player said go on
    bool with_requirements = true;       // install what the mod needs, in the same operation
};

struct NexusFilePick {
    int64_t file_id = 0;
    bool extra = false;               // an optional file: its own folder "<mod> - <label>"
    std::string label;                // the file's title (for an extra's folder name)
    std::string folder;               // "" = from the mod's name (or the label); set to update an installed folder
    std::string key;                  // an nxm link's key and expiry (free accounts)
    int64_t expires = 0;
};

struct NexusInstallRequest {
    int64_t mod_id = 0;
    std::string mod_name;             // the page's title: the main folder's name
    std::vector<NexusFilePick> files; // the main file first, then extras
    std::optional<int> archive_variant;
    bool enable = true;
    bool replace = false;
    std::string archive_variant_label;   // an update or a collection: the version inside the archive, by name (see InstallRequest::variant_name)
};

struct CatalogInstallOutcome {
    enum class Status { Installed, NeedsVariant } status = Status::Installed;
    std::vector<std::string> names;       // the mod folders touched, in install order (requirements first)
    std::vector<std::string> skipped;     // requirements that were already installed
    std::vector<InstallOutcome> installed;
    std::vector<std::string> notes;       // e.g. "the pinned version was not found, the latest was used"
    ArchiveAnalysis needs_variant;        // when status is NeedsVariant: the choices
    std::optional<InstallRequest> resume; // and, when one file was asked for, the install to go on with (see InstallOutcome)
    /// Nexus files the API refused (a free account): install_collection leaves them to the caller.
    std::vector<NexusInstallRequest> needs_website;
};

struct UpdateInfo {
    std::string name;                     // the mod's folder
    std::string source_kind;              // github | generated
    std::string repo;
    std::string installed_version, latest_version;
    bool update_available = false;
    bool ignored = false;                 // the player chose "ignore this version"
    bool digest_missing = false;          // the author published no SHA-256 for the new file: ask before installing it
    int64_t nexus_mod_id = 0, nexus_file_id = 0;   // nexus: the mod and the NEWER file to install
    std::string release_url;              // the release page
    std::string notes;                    // the release changelog, cut short
    std::string error;                    // this one could not be checked (plain language)
};

struct PlanItem {
    CollectionItem item;
    // install: not installed, will be downloaded | present: installed already | differs: installed in another version
    // unknown: no catalog entry (link to the author page) | unavailable: in the catalog but cannot be installed here
    std::string state;
    std::string name;                     // what to show
    std::string installed_version;
    std::string note;                     // plain language reason for "unknown" / "unavailable"
    std::string homepage;
};
struct CollectionPlan {
    Collection collection;
    std::vector<PlanItem> items;
    size_t to_install = 0;
};

struct NexusStatus {
    bool signed_in = false;
    bool user_known = false;
    NexusUser user;
    NexusRate rate;
    bool sso_available = false;
};


struct NexusLinkPreview {
    std::string mod_name, file_name, version;
    std::string replaces;   // the installed mod folder whose files the install overwrites ("" = none)
};

struct NexusLinkInfo {
    int64_t mod_id = 0, file_id = 0;
    std::string file_name, version;
    std::string matched_by;           // name | version | main | newest
};

struct CheckIssue {
    std::string severity;   // "error" | "warning" | "info"
    std::string code;
    std::string subject;
    std::string message;
    std::string message_pt;   // plain PT-BR for the issues the player acts on (empty: show `message`)
};
struct CheckReport {
    std::vector<CheckIssue> issues;
    bool ok() const {
        for (const auto& i : issues)
            if (i.severity == "error") return false;
        return true;
    }
    size_t count(const std::string& severity) const;
};

/// The file "Install" takes when none was chosen: the primary main file, else the newest main one.
const NexusFile* pick_main_file(const NexusFileList& files);

struct PendingReport {
    bool had_pending = false;
    bool applied = false;
    size_t entries = 0;
};

/// An enabled mod that changes the same item tables as the randomizer. Soulbrandt merges them row by row; where both
/// change the same value, the mod higher in the order wins.
struct RandoOtherMod {
    std::string name;
    size_t clashing_rows = 0;
};
struct RandoState {
    bool installed = false;   // mods/Item Randomizer is there and the manager built it
    bool enabled = false;
    bool foreign = false;     // a folder with that name is there, but it is not ours: nothing may replace it
    RandoCode code;
    std::string code_text;
    std::vector<std::string> above;   // enabled mods higher in the order that change item, shop or starting-gear rows: they win
};
struct RandoOutcome {
    InstallOutcome install;
    std::string code_text;
    std::vector<RandoOtherMod> others;
};

class Manager {
public:
    static Result<std::unique_ptr<Manager>> open(ManagerOptions options);
    ~Manager();
    Manager(const Manager&) = delete;
    Manager& operator=(const Manager&) = delete;

    // --- where things are ---
    const Locations& where() const { return loc_; }
    bool game_running() const;

    // --- the mods folder ---
    Result<std::vector<ModView>> list(bool collect_files = false);
    Result<OrderView> order();
    /// The mod profile and its natives (plugins), read fresh. Nothing is written; plugins_allowed.txt is the player's.
    Result<Profile> profile();
    /// Turn a mod on or off. While the game runs the change is queued in state.json and applied when it closes.
    /// With a usable mod profile (soulbrandt.me3) these three refuse with ErrorCode::ProfileActive: the game ignores
    /// load_order.txt then, so the change would silently do nothing. The manager never writes a profile.
    Status set_enabled(const std::string& name, bool on);
    Status move(const std::string& name, const MoveSpec& spec);
    /// Replaces the whole order (names not in `order` follow, off). Same queueing rule.
    Status set_order(const std::vector<OrderEntry>& order);
    /// Takes the names that have no folder any more out of load_order.txt (the player deleted the folder). What the manager knows
    /// about the mod stays, so a folder that comes back is still recognised.
    Status forget_missing();
    /// The translation's movie subtitles live beside Soulbrandt's program, where they cannot be put while the game is
    /// open and where an update of Soulbrandt removes them. True when they were missing and are in now; the same
    /// state is tried only once, and nothing happens without the translation, its pack or a closed game.
    bool complete_movie_subtitles(const OpContext& ctx = {});
    /// The last installation failed for a reason that may go away, and its download is still here for another try.
    bool failed_download_kept() const;
    std::filesystem::path failed_download() const;   // that file; empty when there is none
    void discard_failed_download();
    /// Applies a queued order change when the game is not running. Called automatically by every other call.
    Result<PendingReport> apply_pending();
    Result<ConflictIndex> conflicts(bool only_enabled = true);
    /// Where a whole-file overlap hides a lower mod's changes, and what the manager can do about texture packs. Reads only.
    Result<MergeReport> merge_plan();
    /// Builds (or updates, or removes) the "Combined mods" mod from the plan and puts it above the mods it combines.
    /// Nothing is written unless a texture pack needs it. Safe to call after every change to the mods.
    Result<MergeOutcome> merge_apply(const OpContext& ctx = {});

    // --- install, update, uninstall, variants, fix ---
    Result<ArchiveAnalysis> analyze(const std::filesystem::path& archive);
    /// Compatibility of an archive (file) or an unpacked/installed mod (folder): see compat.hpp. Reads, never extracts to the mods folder.
    Result<CompatReport> compat(const std::filesystem::path& archive_or_folder);
    /// Builds the variants of a DeSPatcher package from the player's own game files and installs them as ordinary mods.
    Result<ConvertOutcome> convert_mod(const ConvertRequest& request, const OpContext& ctx = {});
    Result<InstallOutcome> install_archive(const InstallRequest& request, const OpContext& ctx = {});
    Result<InstallOutcome> make_recipe(const RecipeRequest& request, const OpContext& ctx = {});
    Result<InstallOutcome> install_github(const GithubInstallRequest& request, const OpContext& ctx = {});
    Result<InstallOutcome> switch_variant(const std::string& name, int variant, const OpContext& ctx = {});
    /// Where "Reinstall" would get the files from, without doing anything.
    Result<ReinstallPlan> reinstall_plan(const std::string& name);
    /// Puts the same version of the mod back from the archive the manager kept, else from the same GitHub release. Order, on/off,
    /// notes and colour stay as they are; a restore point is made first. Never touches the network when the kept archive is there.
    Result<InstallOutcome> reinstall(const std::string& name, const OpContext& ctx = {});
    Status uninstall(const std::string& name, const OpContext& ctx = {});
    /// The restore point the last uninstall made (the automatic merge drops its own, see merge.cpp).
    std::string last_uninstall_point_;
    Status fix(const std::string& name, const OpContext& ctx = {});

    /// Installs a catalog entry: what it needs first, then the entry (a downloaded release, or a folder built on this PC
    /// for a "generated" one), then the optional extras. One progress bar for the whole thing.
    Result<CatalogInstallOutcome> install_catalog(const CatalogInstallRequest& request, const OpContext& ctx = {});
    /// What updating a Nexus mod would fetch: the newest file, into the same folder. For the queue, when Nexus only
    /// gives that file from its page.
    Result<NexusInstallRequest> nexus_update_request(const std::string& name);
    /// The order and on / off of a collection's installed mods (the other mods keep their places).
    Status apply_collection_order(const Collection& collection);
    /// Updates one installed mod to its latest release (the same variant, the same options). Mods with no
    /// catalog / GitHub source cannot be updated: a plain error says so.
    Result<InstallOutcome> update_mod(const std::string& name, bool allow_unverified = false, const OpContext& ctx = {});

    // --- the catalog ---
    Result<std::vector<CatalogSourceCfg>> catalog_sources();
    Status set_catalog_sources(const std::vector<CatalogSourceCfg>& sources);
    /// Reads every catalog (the network when `network`, else the saved copies) and remembers the result.
    Result<CatalogData> catalog_refresh(bool network, const OpContext& ctx = {});
    /// What is loaded now (empty before the first refresh).
    CatalogData catalog_loaded();

    // --- updates ---
    /// For every installed mod with a GitHub (or generated) source: the installed and the latest version. One request
    /// per repository. A mod whose repository could not be reached carries `error` and no update.
    /// `include_nexus` adds the mods installed from Nexus (one request each, and only when signed in): that is a request
    /// the player asked for, so the window sets it only for the "Check for updates" button, not for the check at startup.
    Result<std::vector<UpdateInfo>> check_updates(const OpContext& ctx = {}, bool include_nexus = false);

    // --- Nexus Mods (docs/nexus.md) ---
    /// Who is signed in, without any network call (`user_known` is false until the key was checked this session).
    Result<NexusStatus> nexus_status();
    /// Checks the saved key with Nexus (the account name and Premium) and reports the status.
    Result<NexusStatus> nexus_refresh_user();
    /// Checks the personal key the player pasted and, only when Nexus accepts it, keeps it (encrypted for this Windows user).
    Result<NexusStatus> nexus_sign_in(const std::string& key);
    /// The sign-in through the website (nexus_oauth.hpp). Only when ManagerOptions::nexus_oauth has a client id. Blocks until
    /// the player finished in the browser, cancelled (ctx.cancel) or took too long.
    Result<NexusStatus> nexus_sign_in_sso(const NexusOAuthLogin& how, const OpContext& ctx = {});
    Status nexus_sign_out();
    Result<NexusSearchPage> nexus_search(const NexusSearchQuery& query);
    Result<NexusModDetail> nexus_mod(int64_t mod_id);
    Result<NexusFileList> nexus_files(int64_t mod_id);
    /// A picture of a Nexus mod, downloaded once into the cache; returns the local file.
    Result<std::filesystem::path> nexus_thumbnail(const std::string& url);
    /// The pictures and videos of a mod's page: a Nexus mod (nexus_id > 0) or a GitHub repository ("owner/name", its README).
    Result<std::vector<MediaItem>> mod_media(int64_t nexus_id, const std::string& github_repo);
    /// What a mod's GitHub page says: the latest release (version, size of the file, downloads, date) and the README as text, in Portuguese too
    /// when the page has it. Kept for an hour; an older copy is used when GitHub cannot be reached. Uses the network; not under the lock.
    Result<GithubPage> github_page(const std::string& repo, const std::string& asset = {});
    /// Installs files of one Nexus mod: the main file, then optional extras (each its own folder). Premium accounts and
    /// files with direct download go through the API; otherwise the call fails with NexusNeedsWebsite and the player
    /// starts the download on the page (see install_nexus_link).
    Result<CatalogInstallOutcome> install_nexus(const NexusInstallRequest& request, const OpContext& ctx = {});
    /// The nxm link of the website's "Mod Manager Download" button: installs that one file.
    Result<CatalogInstallOutcome> install_nexus_link(const NxmLink& link, const OpContext& ctx = {});
    /// What install_nexus_link would do with this link, for the player to agree to. Changes nothing.
    Result<NexusLinkPreview> preview_nexus_link(const NxmLink& link);
    /// For a mod that came from a file the player downloaded by hand: remembers its Nexus page so updates work.
    /// `file_id` 0 = find the file by its name and version.
    Result<NexusLinkInfo> link_nexus(const std::string& name, int64_t mod_id, int64_t file_id = 0);
    /// What the file's name says about its Nexus page (0 = nothing), without any network call.
    int64_t nexus_guess_mod(const std::string& name);

    // --- requirements (docs/requirements.md; the download queue is RequirementQueue) ---
    /// Installed mods that come from a Nexus page, by mod id.
    Result<std::map<int64_t, InstalledNexusMod>> nexus_installed();
    /// What `roots` need, in the order to install it. Asks Nexus only about these mods; never fails for being offline.
    Result<RequirementPlan> plan_requirements(const std::vector<int64_t>& roots, const std::set<int64_t>& skip = {});
    /// Installed mods that lack a requirement, from stored data only (no network).
    Result<std::vector<InstalledIssue>> check_requirements();
    /// Removes a restore point unless it holds an older copy of a mod.
    Status drop_restore_point_if_unused(const std::string& id);

    // --- collections ---
    /// The player's game as a collection: every mod in load order with its version, variant and on/off state.
    Result<Collection> export_collection(const std::string& name, const std::string& author);
    Result<CollectionPlan> plan_collection(const Collection& collection);
    /// Installs what is missing (one progress bar), then applies on/off and the order of the collection's mods.
    /// `defer_nexus`: its Nexus mods are not installed but returned in `needs_website`, for a queue that also fetches what they need.
    Result<CatalogInstallOutcome> install_collection(const Collection& collection, bool allow_unverified = false, const OpContext& ctx = {}, bool defer_nexus = false);

    // --- the item randomizer (docs/item-randomizer.md) ---
    Result<RandoState> randomizer_state();
    /// Builds "Item Randomizer" from the player's own game with this code, replacing an earlier one (with a restore point).
    Result<RandoOutcome> randomizer_apply(const RandoCode& code, bool enable = true, const OpContext& ctx = {});
    /// Where each moved item is, for the randomizer that is installed.
    Result<std::vector<RandoSpoiler>> randomizer_spoiler();

    // --- restore points ---
    Result<std::vector<RestorePoint>> restore_points();
    Result<RestorePoint> create_restore_point(const std::string& label, const OpContext& ctx = {});
    /// Deletes the points and the copies of mods only they kept. The mods themselves are not touched.
    Status delete_restore_points(const std::vector<std::string>& ids);
    Result<RestoreReport> apply_restore_point(const std::string& id, const OpContext& ctx = {});
    /// A restore point for a bisection session (the search itself lives in the UI layer for now).
    Result<RestorePoint> begin_bisection(const OpContext& ctx = {});

    // --- records and housekeeping ---
    Status set_meta(const std::string& name, const MetaPatch& patch);
    Result<ManagerState> state();
    Result<CheckReport> check();
    /// Deletes trash older than the configured days and old restore points beyond the limits.
    Status housekeeping();

    /// For tests and callers that replace files under the manager: forget the cached game index.
    void reload_game_index();

private:
    explicit Manager(ManagerOptions options);
    struct Op;                     // internal helpers share the lock
    friend struct Op;

    int64_t now() const;
    IHttpClient* http();
    bool running_unlocked() const;
    /// A "Merged textures" folder of an older version becomes "Combined mods", with its place in the order (merge.cpp).
    void migrate_merged_unlocked();
    Status save_state_unlocked();
    const GameIndex* game_index();
    Result<OrderView> order_unlocked();
    Status refuse_with_profile(const OrderView& ov) const;
    Status commit_order(const std::vector<OrderEntry>& next, bool* queued = nullptr);
    Result<PendingReport> apply_pending_unlocked();
    Status refuse_while_running(const std::string& what) const;
    std::filesystem::path staging_dir() const;
    VirusScan virus_scan() const;   // the antivirus a mod is shown to; null when it is not to be asked
    WriteScope write_scope() const;   // where a mod may be written, and what it may never replace (write_plan.hpp)
    Result<ArchiveAnalysis> analyze_unlocked(const std::filesystem::path& archive, ZipArchive* open_zip = nullptr);
    Result<InstallOutcome> install_unlocked(const InstallRequest& request, const OpContext& ctx, double lo, double hi);
    Result<InstallOutcome> install_files_unlocked(const InstallRequest& request, const OpContext& ctx, double lo, double hi);
    Result<InstallOutcome> install_github_unlocked(const GithubInstallRequest& request, const OpContext& ctx, double lo, double hi);
    IReleaseResolver* resolver_unlocked();
    DownloadOptions download_options_unlocked();
    IProcessRunner* runner_unlocked();
    NexusClient* nexus_client_unlocked();
    INexusSource* nexus_unlocked();
    Result<InstallOutcome> install_nexus_file_unlocked(const NexusInstallRequest& rq, const NexusFilePick& pick, const NexusFileList& files, const std::string& folder,
                                                       const OpContext& ctx, double lo, double hi);
    Result<CatalogInstallOutcome> install_nexus_unlocked(const NexusInstallRequest& rq, const OpContext& ctx, double lo, double hi);
    std::string nexus_folder_of(int64_t mod_id, const NexusFilePick& pick, const NexusFileList& files);
    bool main_folder_taken(int64_t mod_id, const std::string& base);
    CatalogLoadOptions catalog_options_unlocked(bool network);
    Result<std::vector<CatalogSourceCfg>> sources_unlocked();
    struct EntryInstall;
    Result<InstallOutcome> install_entry_unlocked(const EntryInstall& what, const OpContext& ctx, double lo, double hi, std::vector<std::string>* notes);
    Result<InstallOutcome> install_generated_unlocked(const EntryInstall& what, const OpContext& ctx, double lo, double hi);
    Result<CatalogInstallOutcome> install_catalog_unlocked(const CatalogInstallRequest& request, const OpContext& ctx, double lo, double hi);
    Result<CollectionPlan> plan_collection_unlocked(const Collection& collection);
    Status apply_collection_order_unlocked(const CollectionPlan& plan, const std::map<std::string, std::string>* folder_of = nullptr);
    Result<NexusInstallRequest> nexus_update_request_unlocked(const std::string& name);
    RandoState randomizer_state_unlocked();
    Result<RandoOutcome> randomizer_apply_unlocked(const RandoCode& code, bool enable, const OpContext& ctx, double lo, double hi);
    Result<std::vector<ModView>> list_unlocked(bool collect_files);
    Result<MergeReport> merge_plan_unlocked(const std::vector<ModView>& views, MergeWork* work);
    void plan_pair_unlocked(const std::vector<ModView>& views, MergeReport& report, std::string* signature);
    Status build_pair_unlocked(const std::vector<ModView>& views, const PairState& pair, MergeWork& work, const OpContext& ctx);
    Result<std::string> readme_kept(const std::string& repo, const std::string& file);
    void tidy_after_op();
    /// Takes the cross-process lock for a change (waiting up to opt_.lock_wait_ms) and re-reads state.json if another
    /// process changed it. On failure `why` is a plain-language "another copy of the manager is busy".
    bool lock_for_change(ProcessLock& lock, Diagnostic* why);
    void refresh_state_unlocked();   // re-read state.json when its file changed behind our back

    ManagerOptions opt_;
    Locations loc_;
    mutable std::mutex mu_;
    ManagerState state_;
    std::filesystem::path cached_now_;          // the kept copy of the archive being installed
    mutable std::mutex failed_mu_;
    std::filesystem::path failed_download_;     // the copy a failed installation left for another try
    std::unique_ptr<HashCache> hashes_;
    std::shared_ptr<struct MergeCache> merge_cache_ = make_merge_cache();   // what each shared file came to (merge.cpp)
    std::unique_ptr<RestoreStore> restore_;
    std::unique_ptr<IHttpClient> owned_http_;
    std::unique_ptr<IReleaseResolver> owned_releases_;
    std::unique_ptr<IProcessRunner> owned_runner_;
    std::shared_ptr<const CatalogData> catalog_;
    std::unique_ptr<IKeyStore> owned_keys_, owned_sessions_;
    std::unique_ptr<NexusClient> owned_nexus_;
    std::optional<GameIndex> game_;
    bool game_loaded_ = false;
    int proc_lock_depth_ = 0;       // > 0 while this object holds the process lock for a change
    std::string state_sig_;         // size+mtime of state.json as last read or written
};

}  // namespace desmm
