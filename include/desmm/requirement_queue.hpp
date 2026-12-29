// SPDX-License-Identifier: MIT
// The download queue of a mod and what it needs: one item at a time, the deepest requirement first, the chosen mod
// last. Every item goes through Manager::install_nexus, the same path as "Install" on one mod, so one call installs
// everything Nexus serves through its API. Only when Nexus refuses a file (NexusNeedsWebsite) the queue waits: it
// opens that file's page once, watches the Downloads folder for that file, installs it and goes on.
// A single mod's install can use the same queue (a plan with one step) to get the same waiting state.
// Nothing here clicks, automates or bypasses anything on the website. See docs/requirements.md.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "desmm/manager.hpp"

namespace desmm {

enum class QueueItemState {
    Pending,
    Installing,            // downloading / verifying / installing through the normal path
    NeedsManualDownload,   // Nexus refused this file: the player downloads it on its page
    NeedsVariant,          // the archive holds several versions: the player picks one
    Done,
    Failed,
    Skipped,
};
const char* to_string(QueueItemState s);

/// One FILE of a mod: Nexus's click is per file, so a mod with a main and an optional file is two items (grouped by mod_id).
struct QueueItem {
    int64_t mod_id = 0;
    std::string mod_name;
    bool is_main = false;                  // a mod the player asked for
    bool is_extra = false;                 // an optional file of it
    std::string label;                     // the extra's title
    bool enable_only = false;              // installed already, only turned off
    std::vector<int64_t> needs;            // direct requirements (mod ids)
    QueueItemState state = QueueItemState::Pending;
    std::string folder;                    // once installed (or the installed one to turn on)
    std::string target;                    // an update: the installed folder this file replaces
    std::string variant_label;             // an update: the version inside the archive to take again
    int64_t file_id = 0;                   // 0 = the main file, chosen when it is its turn
    std::string file_name, version;
    uint64_t size_bytes = 0, size_slack = 0;
    bool replace = false;
    bool enable = true;                    // turned on once installed (a collection may want it off)
    std::optional<int> archive_variant;
    std::vector<std::pair<int, std::string>> variants;   // NeedsVariant: the choices
    struct VariantSize {
        uint64_t files = 0, bytes = 0;
        bool look = true;             // only how the game looks (it stays online)
    };
    std::vector<VariantSize> variant_sizes;              // beside `variants`, same order
    bool manual = false;                   // Nexus refused this file at least once
    // NeedsManualDownload
    std::string page_url;                  // that exact file's download page
    bool page_opened = false;              // false: the browser did not open (or was not asked): show the link
    std::string offered_path;              // a matching file that was in Downloads already: offer it
    std::string mismatch_path;             // a file with the right name and the wrong size: never installed by itself
    uint64_t mismatch_size = 0;
    std::map<std::string, std::pair<uint64_t, int64_t>> baseline;   // what matched when the wait began
    std::string variant_path;              // the downloaded file waiting for a version choice
    // Failed
    ErrorCode error = ErrorCode::Ok;
    std::string message, hint;
    std::string received_path;        // the downloaded file it was installed from (not saved)
    std::string message_pt;           // the PT-BR sentence, when the failure brought one (a package Soulbrandt cannot load)
    double percent = 0;                    // Installing
    std::string step;                      // "download", "verify", "extract", ...
};

/// A collection whose files are still being fetched: its order and on / off go in place after the last one.
struct PendingCollection {
    std::string text;                                    // the code or file the player used
    std::vector<std::pair<std::string, bool>> expected;  // the load order as the queue left it (name, on)
    bool player_changed = false;                         // the player reordered or switched mods meanwhile
};
enum class CollectionOrder {
    None,               // no collection in this queue
    Applied,
    KeptPlayerChanges,  // not applied, so that the player's own changes stay: tell the player
    Failed,             // could not be applied; tried again with the next run
};

struct QueueState {
    bool active = false;                   // there is a queue
    bool running = false, paused = false, cancelled = false, finished = false;
    std::vector<QueueItem> items;
    std::string restore_id;                // one restore point for the whole operation
    int step = 0, total = 0, done = 0;     // "step n of m": n is the item being worked on (1-based; m when finished)
    bool needs_website = false;            // show the website text only when this is true
    int files = 0, mods = 0;               // what is (or would be) queued: files, and the mods they belong to
    int manual_needed = 0;                 // files Nexus has refused so far; known one by one, never guessed
    bool failed = false;
    std::optional<PendingCollection> collection;
    CollectionOrder collection_result = CollectionOrder::None;
    std::string collection_error;          // why, when Failed
    const QueueItem* current() const;
};
Json to_json(const QueueState& s);

struct QueueOptions {
    std::filesystem::path file;            // "" = <manager>/requirements/queue.json
    std::filesystem::path downloads_dir;   // watched (read only, top level) while an item waits for the player
    /// Opens a web page; false when it could not. Null = never opened, the screen shows the link.
    std::function<bool(const std::string& url)> open_page;
    /// Test seam: whether a file is completely written. Null = no partial twin beside it and nobody writes to it.
    std::function<bool(const std::filesystem::path&)> file_complete;
};

struct QueueStart {
    bool only_main = false;                // "only this mod": no requirements
    /// The main mod's files and choices, as the screen's Install button would pass them.
    std::optional<NexusInstallRequest> main;
    /// The same for further chosen mods (a collection, or queues merged).
    std::vector<NexusInstallRequest> more;
    /// The collection this queue completes (its code or file text), if any.
    std::string collection;
    /// The pending collection of a queue this one takes over (ignored when `collection` is given).
    std::optional<PendingCollection> carry;
};

class RequirementQueue {
public:
    /// Loads a saved queue (the program may have been closed in the middle of one).
    RequirementQueue(Manager& manager, QueueOptions options);

    /// Builds the queue from a plan and saves it. Refused while an unfinished queue exists. Call run() next.
    Status start(const RequirementPlan& plan, const QueueStart& how = {});
    QueueState state() const;
    /// What start() would queue, without saving or installing anything: the files, with name and size when signed in.
    Result<QueueState> preview(const RequirementPlan& plan, const QueueStart& how = {}) const;

    /// Installs as far as the API goes. Returns when everything is done, or an item waits, failed or needs a choice.
    QueueState run(const OpContext& ctx = {});
    /// Call about once a second while an item waits: looks for its file and goes on when it has arrived. It takes two
    /// calls that see the same size and time before a file counts as finished.
    QueueState poll(const OpContext& ctx = {});
    /// "Choose the file": the player's own pick (any name; the size must be the file's).
    Result<QueueState> choose_file(const std::filesystem::path& file, const OpContext& ctx = {});
    /// The file that was in Downloads already (offered_path).
    Result<QueueState> accept_offered(const OpContext& ctx = {});
    /// A "Mod Manager Download" link. False when it is not for an item of this queue.
    bool accept_link(const NxmLink& link, const OpContext& ctx = {});
    /// Opens the waiting item's page again. False when there is none or the browser did not open.
    bool reopen_page();
    QueueState choose_variant(int variant, const OpContext& ctx = {});
    /// The failed item again, then the rest.
    QueueState retry(const OpContext& ctx = {});
    /// Leaves the missing requirements out and installs the chosen mod.
    QueueState install_main_anyway(const OpContext& ctx = {});
    /// Leaves out the item that waits for the player and goes on with the rest.
    QueueState skip_current(const OpContext& ctx = {});
    void pause();                          // "continue later": the current install finishes, nothing new starts
    QueueState resume(const OpContext& ctx = {});
    void cancel();                         // stops and forgets the queue; what is installed stays

private:
    struct Found {
        uint64_t size = 0;
        int64_t time = 0;
    };
    static std::vector<QueueItem> items_of(const RequirementPlan& plan, const QueueStart& how);
    QueueState snapshot_unlocked() const;
    void save_unlocked();
    void load();
    void drive(const OpContext& ctx);
    void tidy_cancelled();                 // forgets a cancelled queue; the caller holds run_mu_
    struct Tidy;                           // does it on entry and exit of every operation that holds run_mu_
    void install_item(size_t i, const OpContext& ctx);
    void install_downloaded(size_t i, const std::filesystem::path& file, const OpContext& ctx);
    void finished_item(size_t i, const std::vector<std::string>& names, const std::vector<std::string>& restore_points);
    void fail_item(size_t i, const Diagnostic& d);
    bool target_gone(size_t i);            // the folder an update was for has been removed: left out
    bool take_variant_label(size_t i, const std::vector<ArchiveVariant>& variants);
    std::vector<std::pair<std::string, bool>> current_order();
    void note_player_changes();
    void remember_order();
    void finish_collection();
    void begin_waiting(size_t i, const NexusFile& f);
    bool ensure_restore_point(const OpContext& ctx, size_t i);
    void place_above_requirements(size_t i, const std::vector<std::string>& names);
    std::vector<std::filesystem::path> candidates(const QueueItem& item) const;
    bool complete(const std::filesystem::path& p) const;
    int current_index() const;             // the first item that is not Done / Skipped, -1 when none
    OpContext watch(const OpContext& ctx, size_t i);

    // "an operation is running": unlike a mutex, the running thread itself may ask (cancel() from a progress callback)
    struct Busy {
        std::atomic<bool> held{false};
        bool try_lock() { return !held.exchange(true); }
        void unlock() { held = false; }
    };

    Manager& m_;
    QueueOptions o_;
    mutable std::mutex mu_;
    Busy run_mu_;
    bool active_ = false, running_ = false, paused_ = false, cancelled_ = false;
    std::atomic<bool> stop_{false};
    std::vector<QueueItem> items_;
    std::string restore_id_;
    std::optional<PendingCollection> collection_;
    CollectionOrder collection_result_ = CollectionOrder::None;
    std::string collection_error_;
    std::map<std::string, std::pair<uint64_t, int64_t>> seen_;   // what the last poll saw
    std::map<size_t, std::pair<std::string, int64_t>> keys_;     // nxm key and expiry: in memory only
};

/// "name.zip" or the browser's "name (1).zip", ignoring case.
bool matches_download_name(const std::string& file_name, const std::string& expected);

}  // namespace desmm
