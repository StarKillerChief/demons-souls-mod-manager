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
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "desmm/classify.hpp"
#include "desmm/conflicts.hpp"
#include "desmm/download.hpp"
#include "desmm/error.hpp"
#include "desmm/http.hpp"
#include "desmm/load_order.hpp"
#include "desmm/locator.hpp"
#include "desmm/process_lock.hpp"
#include "desmm/progress.hpp"
#include "desmm/restore.hpp"
#include "desmm/sources.hpp"
#include "desmm/state.hpp"
#include "desmm/zip_reader.hpp"

namespace desmm {

struct ManagerOptions {
    LocateOptions locate;
    IHttpClient* http = nullptr;            // not owned; null = the platform client, created when first needed
    IReleaseResolver* releases = nullptr;   // not owned; null = GitHub over `http`
    INexusSource* nexus = nullptr;          // not owned; null = NexusUnavailable
    std::function<int64_t()> clock;         // unix seconds; null = the system clock
    std::function<bool()> game_running;     // null = look for Soulbrandt.exe's process
    ZipLimits zip_limits;
    UrlPolicy url_policy;
    int download_attempts = 3;
    int download_retry_ms = 1000;
    RestoreLimits restore_limits;
    int trash_days = 7;
    std::string app_version = "0.1.0";
    bool apply_pending_on_open = true;
    int lock_wait_ms = 30000;               // how long a change waits for another process (UI / CLI) to finish its own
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
};

struct OrderView {
    std::vector<OrderEntry> file;         // load_order.txt, resolved against the folders
    std::optional<std::vector<OrderEntry>> pending;   // queued while the game ran
    std::vector<OrderEntry> effective;    // pending if any, else file
    std::vector<std::string> dropped;     // names in the file with no folder
    std::vector<std::string> duplicates;  // names listed twice in the file
};

struct ArchiveVariant {
    int index = 0;
    std::string path;       // content root inside the archive
    std::string label;      // "Option A"
    size_t files = 0;       // files the game would use
    uint64_t bytes = 0;
    Kind kind = Kind::Look; // from the file names alone
};

struct ArchiveAnalysis {
    std::string archive;           // the file name
    std::string suggested_name;    // folder name for the mod
    std::vector<ArchiveVariant> variants;   // one entry when there is nothing to choose
    bool needs_choice = false;     // more than one: "Two versions"
    bool loose = false;            // no game folders in it: the files are loose (it will land under Needs attention)
    size_t files = 0;
    uint64_t bytes = 0;
};

struct InstallRequest {
    std::filesystem::path archive;
    std::string name;                 // folder name; empty = from the archive's file name
    std::optional<int> variant;       // required when the archive has several
    bool enable = false;              // a mod from a file lands off; a catalog's lands on
    bool replace = false;             // the mod exists: replace it (an update)
    ModSource source;                 // recorded as is (kind "file" when empty)
    std::string version;
    std::string reason;               // restore point reason override ("update"); default install / update
};

struct InstallOutcome {
    enum class Status { Installed, NeedsVariant } status = Status::Installed;
    std::string name;
    bool replaced = false;
    bool enabled = false;            // the mod's on/off after the install
    bool order_queued = false;       // the order change waits for the game to close
    std::string restore_id;
    ModInfo info;                    // the installed folder, classified
    ArchiveAnalysis analysis;        // always filled; for NeedsVariant it lists the choices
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
};

struct MetaPatch {
    std::optional<std::string> note, color, group, ignored_update_version;
};

struct CheckIssue {
    std::string severity;   // "error" | "warning" | "info"
    std::string code;
    std::string subject;
    std::string message;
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

struct PendingReport {
    bool had_pending = false;
    bool applied = false;
    size_t entries = 0;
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
    /// Turn a mod on or off. While the game runs the change is queued in state.json and applied when it closes.
    Status set_enabled(const std::string& name, bool on);
    Status move(const std::string& name, const MoveSpec& spec);
    /// Replaces the whole order (names not in `order` follow, off). Same queueing rule.
    Status set_order(const std::vector<OrderEntry>& order);
    /// Applies a queued order change when the game is not running. Called automatically by every other call.
    Result<PendingReport> apply_pending();
    Result<ConflictIndex> conflicts(bool only_enabled = true);

    // --- install, update, uninstall, variants, fix ---
    Result<ArchiveAnalysis> analyze(const std::filesystem::path& archive);
    Result<InstallOutcome> install_archive(const InstallRequest& request, const OpContext& ctx = {});
    Result<InstallOutcome> install_github(const GithubInstallRequest& request, const OpContext& ctx = {});
    Result<InstallOutcome> switch_variant(const std::string& name, int variant, const OpContext& ctx = {});
    Status uninstall(const std::string& name, const OpContext& ctx = {});
    Status fix(const std::string& name, const OpContext& ctx = {});

    // --- restore points ---
    Result<std::vector<RestorePoint>> restore_points();
    Result<RestorePoint> create_restore_point(const std::string& label, const OpContext& ctx = {});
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
    Status save_state_unlocked();
    const GameIndex* game_index();
    Result<OrderView> order_unlocked();
    Status commit_order(const std::vector<OrderEntry>& next, bool* queued = nullptr);
    Result<PendingReport> apply_pending_unlocked();
    Status refuse_while_running(const std::string& what) const;
    std::filesystem::path staging_dir() const;
    Result<ArchiveAnalysis> analyze_unlocked(const std::filesystem::path& archive, ZipArchive* open_zip = nullptr);
    Result<InstallOutcome> install_unlocked(const InstallRequest& request, const OpContext& ctx, double lo, double hi);
    Result<std::vector<ModView>> list_unlocked(bool collect_files);
    void tidy_after_op();
    /// Takes the cross-process lock for a change (waiting up to opt_.lock_wait_ms) and re-reads state.json if another
    /// process changed it. On failure `why` is a plain-language "another copy of the manager is busy".
    bool lock_for_change(ProcessLock& lock, Diagnostic* why);
    void refresh_state_unlocked();   // re-read state.json when its file changed behind our back

    ManagerOptions opt_;
    Locations loc_;
    mutable std::mutex mu_;
    ManagerState state_;
    std::unique_ptr<HashCache> hashes_;
    std::unique_ptr<RestoreStore> restore_;
    std::unique_ptr<IHttpClient> owned_http_;
    std::unique_ptr<IReleaseResolver> owned_releases_;
    NexusUnavailable nexus_stub_;
    std::optional<GameIndex> game_;
    bool game_loaded_ = false;
    int proc_lock_depth_ = 0;       // > 0 while this object holds the process lock for a change
    std::string state_sig_;         // size+mtime of state.json as last read or written
};

}  // namespace desmm
