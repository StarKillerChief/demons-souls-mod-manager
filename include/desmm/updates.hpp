// SPDX-License-Identifier: MIT
// Two kinds of "there is a newer one": Soulbrandt (the game port; we only tell the player, it updates itself) and this program
// (which downloads, checks and replaces itself). docs/architecture.md, "Updates".
//
// The self update trusts GitHub and HTTPS: the SHA-256 comes from the same release as the file, so it catches a damaged or cut
// download, NOT a hijacked account or release.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "desmm/error.hpp"
#include "desmm/http.hpp"
#include "desmm/sources.hpp"

namespace desmm::updates {

inline constexpr const char* kManagerRepo = "StarKillerChief/demons-souls-mod-manager";
inline constexpr const char* kSoulbrandtRepo = "JonathanDC64/Soulbrandt";
/// The highest Soulbrandt version this program was tested with. Raise it when a newer one has been checked.
inline constexpr const char* kSoulbrandtTested = "0.2.2";
inline constexpr const char* kManifestName = "desmm-update.json";

/// Where releases are asked for. The repositories are fixed in the build. `test_base` is for the end-to-end checks only and is
/// accepted solely as "http://127.0.0.1:<port>" (see valid_test_base); when set, only that server is ever contacted.
struct Server {
    std::string test_base;
    std::string api_base() const { return test_base.empty() ? "https://api.github.com" : test_base; }
};
bool valid_test_base(const std::string& url);

/// HTTPS on github.com, api.github.com or a *.githubusercontent.com host (or the loopback test server).
bool allowed_url(const std::string& url, const Server& server);

/// Refuses every address, and every redirect target, that allowed_url refuses.
class GuardedHttp final : public IHttpClient {
public:
    GuardedHttp(IHttpClient& inner, Server server) : inner_(inner), server_(std::move(server)) {}
    Status get(const HttpRequest& request, const HttpCallbacks& callbacks) override;

private:
    IHttpClient& inner_;
    Server server_;
};

Result<std::vector<ReleaseInfo>> fetch_releases(IHttpClient& http, const Server& server, const std::string& repo);

/// "v1.2.3" / "1.2" (a stable version tag): the version without the "v"; "" for anything else (ffx-*, pre-releases).
std::string stable_version_of_tag(const std::string& tag);

struct GameRelease {
    std::string version;
    std::string page_url;
};
std::optional<GameRelease> newest_soulbrandt(const std::vector<ReleaseInfo>& releases);
/// True when `installed` can be ordered and is newer than kSoulbrandtTested.
bool newer_than_tested(const std::string& installed);

struct Manifest {
    std::string version;
    std::string file;
    uint64_t size = 0;
    std::string sha256;
    std::vector<std::string> notes_en, notes_pt;
};
Result<Manifest> parse_manifest(const std::string& json);

struct ManagerRelease {
    Manifest manifest;
    std::string url;        // the package
    std::string page_url;   // the release page
};
/// The newest stable release that has the manifest and is NEWER than `current`; empty when there is none (never a downgrade).
Result<std::optional<ManagerRelease>> find_manager_update(IHttpClient& http, const Server& server, const std::string& current);

// --- replacing the program -------------------------------------------------------------------------------------------
//
//   <program>\.update\journal.json   what is being done: from, to, state (staged | swapping | swapped | done | rolled_back)
//   <program>\.update\download\      the verified package
//   <program>\.update\new\           its files
//   <program>\.update\old\           the files they replace, kept until the new program has started properly
//   <program>\.update\updater.exe    a copy of the running program: it does the swap after the program has closed
//   <program>\.update\started        written by the new program once its window is up
//
// Only the files that are in the package are touched. Each one is replaced by a rename over it (the old one was copied first), so
// no file is ever missing; the program's .exe goes last.

/// Why an update did not happen, in words the window has a sentence for.
enum class Fail { None, Network, Cancelled, Damaged, Size, Space, ReadOnly, Package, Busy };

struct StageOptions {
    std::filesystem::path program_dir;
    std::string exe_name = "desmm-ui.exe";   // the running program's file name (the package's desmm-ui.exe goes there)
    std::string current_version;
    std::function<uint64_t(const std::filesystem::path&)> free_space;   // tests; default: the disk's own answer
};

struct StageResult {
    Fail fail = Fail::None;
    std::string detail;     // plain English, for the log
    bool ok() const { return fail == Fail::None; }
};

using StageProgress = std::function<void(const std::string& step, uint64_t done, uint64_t total)>;   // download | verify | extract

/// True when files can be created in the program's folder (without asking for administrator rights).
bool folder_writable(const std::filesystem::path& program_dir);

/// Downloads, verifies and unpacks the release beside the program. Nothing of the program is touched.
StageResult stage_update(IHttpClient& http, const Server& server, const ManagerRelease& release, const StageOptions& options,
                         const StageProgress& progress, const std::atomic<bool>* cancel);
/// The same from a package already on disk (stage_update after its download).
StageResult stage_package(const std::filesystem::path& zip, const Manifest& manifest, const StageOptions& options, const StageProgress& progress,
                          const std::atomic<bool>* cancel);

struct Journal {
    std::string state, from, to, exe_name;
    std::vector<std::pair<std::string, bool>> files;   // path below the program folder, and whether it existed before
    std::vector<std::string> relaunch;                 // the arguments the program is started again with
};
std::filesystem::path work_dir(const std::filesystem::path& program_dir);
std::optional<Journal> read_journal(const std::filesystem::path& program_dir);
bool write_journal(const std::filesystem::path& program_dir, const Journal& journal);

/// Copies the old files aside and moves the new ones over them (state swapping -> swapped). `fail_after` (tests): stop after this
/// many files, leaving things as a power cut would.
bool swap_in(const std::filesystem::path& program_dir, std::string* error = nullptr, size_t fail_after = size_t(-1));
/// Puts the old files back (state rolled_back). Safe to run again after an interruption.
bool roll_back(const std::filesystem::path& program_dir, std::string* error = nullptr);

struct ApplyHooks {
    /// Waits until the program that asked for the update has ended. False: it did not (nothing is touched then).
    std::function<bool()> wait_for_program;
    /// Starts the new program and waits until it wrote the `started` file. False: it did not start properly (and is stopped).
    std::function<bool(const std::filesystem::path& exe, const std::vector<std::string>& args, const std::filesystem::path& started)> start_and_confirm;
    std::function<void(const std::filesystem::path& exe, const std::vector<std::string>& args)> start;
};
/// What updater.exe does. 0 = the new version runs; 1 = rolled back (the old one was started again); 2 = nothing was touched.
int apply_update(const std::filesystem::path& program_dir, const ApplyHooks& hooks);

enum class Startup { Nothing, Updated, Failed, Recovered, Wait };   // Wait: an update is running right now, leave at once
/// Called by the program before anything else: finishes or undoes an update that was interrupted and tidies up.
Startup recover_on_start(const std::filesystem::path& program_dir, const std::string& running_version, bool after_update, bool update_failed);
/// The new program says it started properly.
void mark_started(const std::filesystem::path& program_dir, const std::string& version);
/// Removes .update once nothing needs it (false: something is still in use; try again later).
bool clean_up(const std::filesystem::path& program_dir);

}  // namespace desmm::updates
