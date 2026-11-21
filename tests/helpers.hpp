// SPDX-License-Identifier: MIT
// Synthetic fixtures only: temp folders, loose files and zips built in the tests. No game data.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "desmm/manager.hpp"
#include "desmm/util.hpp"
#include "testing.hpp"

namespace fs = std::filesystem;

namespace th {


/// A fresh empty folder under the build tree's test-tmp (never %APPDATA%), removed at the end.
class TempDir {
public:
    TempDir();
    ~TempDir();
    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    const fs::path& path() const { return p_; }
    fs::path operator/(const std::string& s) const { return p_ / desmm::path_from_utf8(s); }

private:
    fs::path p_;
};

void write_file(const fs::path& p, const std::string& content);
std::string read_file(const fs::path& p);
/// Creates `rel` ('/'-separated) below `root` with the given content.
void put(const fs::path& root, const std::string& rel, const std::string& content = "x");

/// "rel path" -> size + content hash of every file below `dir` (for comparing folders).
std::map<std::string, std::string> snapshot(const fs::path& dir);
/// Sorted names of the entries (files and folders) directly in `dir`.
std::vector<std::string> list_dir(const fs::path& dir);

struct ZEntry {
    std::string name;
    std::string data;
    bool packed = false;   // deflate the data
    bool is_dir = false;
    uint32_t ext_attr = 0;          // the zip's external attributes (Unix mode in the high 16 bits)
    bool encrypted = false;
    int64_t declared_size = -1;     // override the declared uncompressed size (a lying entry)
    bool corrupt_data = false;      // flip bytes inside the stored data
};
std::string build_zip(const std::vector<ZEntry>& entries);
void write_zip(const fs::path& p, const std::vector<ZEntry>& entries);
ZEntry file(const std::string& name, const std::string& data = "x", bool packed = false);

/// A test manager over `root`: mods in root/mods, the manager's folder beside it. Never reads the environment,
/// never looks for a running game, never touches the network.
struct Env {
    explicit Env(bool game_running_initially = false);
    TempDir root;
    bool running = false;
    int64_t clock = 1800000000;
    fs::path mods() const { return root / "mods"; }
    fs::path manager() const { return root / "mods-manager"; }
    desmm::ManagerOptions options();
    std::unique_ptr<desmm::Manager> open();
    desmm::Manager& mgr();
    std::unique_ptr<desmm::Manager> owned;
};

/// Names of the entries in `dir`: used to prove nothing of ours lives in the mods folder.
std::vector<std::string> mods_entries(const fs::path& mods);

}  // namespace th
