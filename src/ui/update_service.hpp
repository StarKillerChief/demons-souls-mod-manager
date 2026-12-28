// SPDX-License-Identifier: MIT
// What the window knows about newer versions (Soulbrandt's and its own) and how it asks for an update. Separate from Backend: it
// is about the programs, not the mods. CoreUpdates is the real one (GitHub); FixtureUpdates invents answers for snapshots.
#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "desmm/updates.hpp"

namespace desmm::ui {

struct ReleaseCheck {
    // this program
    std::string manager_version;              // a newer one; "" = none
    uint64_t manager_size = 0;
    std::vector<std::string> notes_en, notes_pt;
    std::string manager_page;                 // its release page
    // Soulbrandt: the newest stable release published, whatever is installed ("" = unknown)
    std::string game_version;
    std::string game_page;
    bool game_ok = false, manager_ok = false;   // GitHub answered (false = offline, or something odd)
};

using UpdateProgress = updates::StageProgress;

class UpdateService {
public:
    virtual ~UpdateService() = default;
    /// The running version of this program.
    virtual std::string current_version() const = 0;
    /// Blocks. Never fails out loud: offline, or anything odd, is simply "nothing new".
    virtual ReleaseCheck check() = 0;
    /// Blocks: download, verify and unpack beside the program. Nothing of the program changes.
    virtual updates::StageResult prepare(const UpdateProgress& progress, const std::atomic<bool>* cancel) = 0;
    /// Hands over to the updater. True: the window must now close (the updater waits for that, swaps, and starts the program again).
    virtual bool apply() = 0;
};

struct CoreUpdatesOptions {
    std::string current_version;
    std::filesystem::path program_dir;
    std::filesystem::path exe;                   // the running program
    updates::Server server;                      // empty test_base = GitHub
    std::vector<std::string> relaunch;           // what the program is started again with
    std::function<void(const std::string&)> log;
};

class CoreUpdates final : public UpdateService {
public:
    explicit CoreUpdates(CoreUpdatesOptions options);
    ~CoreUpdates() override;
    std::string current_version() const override { return opt_.current_version; }
    ReleaseCheck check() override;
    updates::StageResult prepare(const UpdateProgress& progress, const std::atomic<bool>* cancel) override;
    bool apply() override;

private:
    CoreUpdatesOptions opt_;
    std::unique_ptr<IHttpClient> http_;
    std::mutex mu_;   // the check and the update run on different threads
    std::optional<updates::ManagerRelease> release_;
};

class FixtureUpdates final : public UpdateService {
public:
    ReleaseCheck answer;
    updates::StageResult prepare_result;
    std::string current = "0.1";
    bool hold = false;          // prepare() stops half way and the window stays on the progress dialog (for its picture)
    int prepared = 0, applied = 0;
    std::string current_version() const override { return current; }
    ReleaseCheck check() override { return answer; }
    updates::StageResult prepare(const UpdateProgress& progress, const std::atomic<bool>*) override {
        ++prepared;
        if (progress) progress("download", answer.manager_size * 9 / 14, answer.manager_size);
        return prepare_result;
    }
    bool apply() override {
        ++applied;
        return true;
    }
};

/// The updater process (updater.exe --apply-update <program folder> --wait-pid <n>): no window. Returns the exit code.
int run_updater(const std::filesystem::path& program_dir, unsigned long wait_pid);
/// Starts `exe` with `args` detached from this process. False on failure.
bool start_program(const std::filesystem::path& exe, const std::vector<std::string>& args);

}  // namespace desmm::ui
