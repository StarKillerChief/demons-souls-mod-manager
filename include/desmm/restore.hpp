// SPDX-License-Identifier: MIT
// Restore points: <manager>/restore/<id>/ holds
//   meta.json        the point's record: label, reason, the folder list with tree hashes, the folders it displaced
//   load_order.txt   a copy of the order file at that moment
//   state.json       a copy of the manager's records at that moment
//   folders/<name>/  the mod folders the operation replaced or removed, MOVED there rather than deleted
// and trash/<name>-<timestamp>/ holds uninstalled mods for 7 days (a restore point can point at a trash folder).
//
// A point describes the mods folder as it was BEFORE the operation that created it. Restoring rebuilds that state:
// every folder is found by (name, tree hash) either in the mods folder or in the displaced folders of this or any
// later point or in the trash, so a chain of operations can be walked back. Restoring first creates a point of the
// current state, so it can be undone too.
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "desmm/error.hpp"
#include "desmm/progress.hpp"

namespace desmm {

struct TreeInfo {
    std::string name;
    std::string tree_hash;   // SHA-256 over the sorted (path, size, file hash) list; independent of timestamps
    size_t files = 0;
    uint64_t bytes = 0;
};

/// Hashes mod folders, remembering results by a cheap signature (paths, sizes, modification times) so a folder that
/// did not change is not read again. The cache is a file in the manager's folder.
class HashCache {
public:
    explicit HashCache(std::filesystem::path cache_file);
    Result<TreeInfo> tree(const std::filesystem::path& folder, const std::string& name, const OpContext& ctx = {});
    void save();
    void forget(const std::filesystem::path& folder);

private:
    struct Entry {
        std::string sig, hash;
        size_t files = 0;
        uint64_t bytes = 0;
    };
    std::filesystem::path file_;
    std::map<std::string, Entry> entries_;
    bool dirty_ = false;
};

struct Displaced {
    std::string name;
    std::string kind;        // "replaced" | "removed"
    std::string location;    // "restore" (inside this point) | "trash"
    std::string path;        // relative to the manager's folder
    std::string tree_hash;
};

struct RestorePoint {
    std::string id;
    std::string label;       // what the user sees ("Before installing HD Textures")
    std::string reason;      // "install" | "update" | "uninstall" | "variant" | "bisect" | "restore" | "manual" | "fix"
    std::string created;     // YYYYMMDD-HHMMSS (UTC)
    int64_t created_unix = 0;
    bool load_order_present = false;   // load_order.txt existed
    std::vector<TreeInfo> folders;     // the mods folder at that moment
    std::vector<Displaced> displaced;
};

struct RestoreReport {
    std::string restored_id;
    std::string undo_id;                         // the point made of the state before restoring
    std::vector<std::string> kept;               // folders already identical
    std::vector<std::string> restored;           // folders brought back or replaced
    std::vector<std::string> set_aside;          // folders that were not in the point (kept in the undo point)
};

struct RestoreLimits {
    size_t max_count = 25;
    int max_age_days = 30;
};

class RestoreStore {
public:
    RestoreStore(std::filesystem::path manager_dir, std::filesystem::path mods_dir, HashCache& cache);

    /// Snapshots the mods folder (hashes, order file, records). `now` is a unix time (the caller's clock).
    Result<RestorePoint> create(const std::string& reason, const std::string& label, int64_t now, const OpContext& ctx = {});
    /// Moves mods/<name> (or any folder given) into the point's folders/ and records it. The point is saved.
    Status displace(RestorePoint& p, const std::string& name, const std::string& kind, const std::filesystem::path& from);
    /// Records a folder that went to the trash instead. The point is saved.
    Status record_trashed(RestorePoint& p, const std::string& name, const std::filesystem::path& trash_folder, const std::string& tree_hash);
    Status save(const RestorePoint& p);

    std::vector<RestorePoint> list() const;   // oldest first
    Result<RestorePoint> get(const std::string& id) const;
    Status remove(const std::string& id);
    /// Deletes points the player chose. A copy of a mod that a point left behind still needs goes to that point first.
    Status remove_chosen(const std::vector<std::string>& ids);
    /// Removes the oldest points beyond the limits. Returns how many went. Always keeps the newest point.
    size_t prune(const RestoreLimits& limits, int64_t now);

    /// Rebuilds the mods folder, load_order.txt and the records to the state of point `id`.
    /// Nothing is changed unless every folder can be found. The mods folder must not be in use by the game.
    Result<RestoreReport> apply(const std::string& id, int64_t now, const OpContext& ctx = {});

    std::filesystem::path point_dir(const std::string& id) const { return restore_dir() / id; }
    std::filesystem::path restore_dir() const { return manager_ / "restore"; }
    std::filesystem::path state_file() const { return manager_ / "state.json"; }

private:
    Result<std::filesystem::path> find_source(const std::string& name, const std::string& hash) const;
    std::filesystem::path manager_, mods_;
    HashCache& cache_;
};

// --- trash -----------------------------------------------------------------------------------------------------------

/// Moves `folder` to <manager>/trash/<name>-<timestamp>. Returns the new path.
Result<std::filesystem::path> trash_folder(const std::filesystem::path& manager_dir, const std::filesystem::path& folder, const std::string& name, int64_t now);
/// Deletes trash entries older than `days`. Returns how many.
size_t purge_trash(const std::filesystem::path& manager_dir, int64_t now, int days = 7);

}  // namespace desmm
