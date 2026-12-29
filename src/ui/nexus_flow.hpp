// SPDX-License-Identifier: MIT
// Connects the download queue to the Nexus window: when an item waits for the player, the window opens that file's page;
// when the file arrives it is checked against what Nexus listed, handed to the queue's normal install and the next item
// is opened. The window appears only when Nexus refuses a file (Premium never sees it). See docs/requirements.md.
#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "desmm/requirement_queue.hpp"
#include "ui/loc.hpp"
#include "ui/nexus_window.hpp"

namespace desmm::ui {

/// Queues files the API refused (dependencies first, the chosen mods last). An unfinished queue is merged in, so
/// "Continue later" followed by another Install loses nothing. Does network calls: not on the UI thread.
/// `collection` = the code or file text when the request comes from a collection: its order and on / off are put in
/// place after the last file.
Status queue_manual_downloads(Manager& manager, RequirementQueue& queue, std::vector<NexusInstallRequest> wanted, const std::string& collection = {},
                              const std::set<int64_t>& skip = {});

enum class NexusFlowEnd {
    Finished,       // everything is installed
    Later,          // the player closed the window with several mods left: the queue is kept
    Closed,         // the player closed the window and nothing else was left: the queue is forgotten
    Cancelled,      // the player gave up the only mod there was
    Fallback,       // no window: the file has to be downloaded in the browser (the queue watches Downloads)
    NeedsVariant,   // the archive holds several versions: ask, then choose_variant()
    Failed,         // an install failed; the queue is kept
};

/// What the player interrupted by closing the window (after being asked).
enum class NexusStop { None, Download, Install };

struct NexusFlowDeps {
    RequirementQueue* queue = nullptr;
    const Localizer* loc = nullptr;
    std::filesystem::path download_dir;   // the manager's own folder for received files
    std::filesystem::path profile_dir;    // the window's own browser data: a mark in it says the player has signed in there before ("" = not asked)
    NexusWindowFactory make_window;       // null = never a window
    /// Runs `op` away from the UI thread, then `after` on it. In tests both run at once.
    std::function<void(std::function<void(const OpContext&)> op, std::function<void()> after)> run;
    std::function<void(const std::string& url)> open_browser;
    std::function<void(NexusFlowEnd end, const QueueState& state)> ended;
    std::function<void()> installed;      // one more item is installed (refresh the library)
    std::function<std::string(bool& options)> pad;   // the button pictures the program shows now: "ps", "xbox" or ""
    std::function<void(const std::string& line)> log;   // only redacted addresses are ever passed
};

/// UI thread only.
class NexusFlow final : public INexusWindowEvents {
public:
    explicit NexusFlow(NexusFlowDeps deps);
    ~NexusFlow() override;

    void resume();                        // starts or goes on with the saved queue
    void tick();                          // about once a second while active()
    void choose_variant(int variant);
    /// The player does not want the mod that waits for that choice: its file is deleted and the rest goes on.
    void give_up_current();
    /// A "Mod Manager Download" link; true when it is for the item being waited for.
    bool offer_link(const std::string& link);
    bool active() const { return active_; }
    bool window_open() const { return window_ && window_->is_open(); }
    bool fallback() const { return fallback_; }
    /// While `ended` runs: what the player interrupted.
    NexusStop stopped() const { return stopped_; }
    /// The program is closing: what is on the worker stops at its next step.
    void abort() { *cancel_ = true; }
    /// The controller answers the window while it is open.
    void pad_button(PadButton b, bool down, PadFamily f) { if (window_open()) window_->pad_button(b, down, f); }
    void pad_axis(PadAxis a, float v, PadFamily f) { if (window_open()) window_->pad_axis(a, v, f); }
    void activate() { if (window_open()) window_->activate(); }

    void on_address(const std::string& url) override;
    bool on_download_start(const std::string& url, const std::string& content_disposition, int64_t total, std::filesystem::path* target) override;
    void on_download_progress(uint64_t received, int64_t total) override;
    void on_download_done(const std::filesystem::path& file) override;
    void on_download_interrupted(const std::filesystem::path& file) override;
    void on_nxm(const std::string& link) override;
    void on_open_external(const std::string& url) override;
    void on_open_in_browser() override;
    void on_close() override;
    void on_ask(bool stop) override;
    void on_failed(const std::string& why) override;

    /// The window's texts for this state (also used for the snapshots).
    NexusView view(const QueueState& s) const;
    void set_signing_in(bool on) { signing_in_ = on; }
    void set_asking(bool on, bool installing = false) { asking_ = on, installing_ = installing; }
    void set_download(uint64_t received, int64_t total);
    void clear_download() { downloading_ = false; }

private:
    void run(std::function<void(const OpContext&)> op);
    void settle();
    std::filesystem::path kept_file(const QueueState& s) const;
    void clean_downloads() const;
    void end(NexusFlowEnd why);
    NexusStop working(const QueueState& s) const;   // what closing the window now would interrupt
    void leave(NexusStop what);
    void show(const QueueState& s);
    void log(const std::string& line) const;
    static const QueueItem* waiting(const QueueState& s);

    NexusFlowDeps d_;
    std::unique_ptr<INexusWindow> window_;
    NexusView shown_;
    bool active_ = false, fallback_ = false, window_failed_ = false;
    bool busy_ = false;                   // an operation is on the worker
    bool signing_in_ = false, downloading_ = false;
    bool installing_ = false;             // the received file is being installed
    bool asking_ = false;                 // the window asks whether to stop
    bool stopping_ = false;               // the player said so: the installation ends at its next step
    NexusStop stopped_ = NexusStop::None;
    std::shared_ptr<std::atomic<bool>> cancel_ = std::make_shared<std::atomic<bool>>(false);
    bool first_time_ = false;             // nobody has signed in inside this window yet
    bool session_checked_ = false;        // this window has already begun with the sign-in, or did not need to
    void signed_in_there();
    void open_page(const std::string& url);
    void ask_account(const std::string& then);
    uint64_t received_ = 0;
    int64_t total_ = -1;
    std::string page_;                    // the page asked for
    std::string browser_page_;            // the page already opened in the browser (fallback)
    std::string warning_;                 // shown instead of the usual second line
    std::filesystem::path arrived_;       // a received file not yet handed to the queue
    int installed_count_ = 0;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace desmm::ui
