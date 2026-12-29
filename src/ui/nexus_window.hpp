// SPDX-License-Identifier: MIT
// The Nexus download window behind an interface: the flow (nexus_flow.hpp) talks to this, tests give it a fake, the
// real one is WebView2 (nexus_window_win32.cpp). The page is Nexus's own: nothing here clicks, scripts, scrolls,
// hides or changes anything on it.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ui/input.hpp"

namespace desmm::ui {

enum class RowTone { Waiting, Done, Queued, Failed };

struct NexusRow {
    std::string name, state;   // "1. Name" and what it is doing
    RowTone tone = RowTone::Queued;
};

/// Everything the window's own parts show (the address line comes from the page itself).
struct NexusView {
    std::string title, heading, sub;
    bool warning = false;          // `sub` tells the player something went wrong
    float progress = -1;           // 0..1; below 0 = no bar
    std::vector<NexusRow> rows;
    std::string back, reload, open_browser, close, premium;
    std::string pad;               // "ps" | "xbox": the buttons show the controller's; "" = keyboard and mouse
    bool can_back = false;         // the page has one before it (known by the window itself)
    bool pad_options = false;      // a PS4 / PS5 pad: its Start is called Options
    std::string card_move, card_click;   // the card over the page for a moment each time the window opens (only with a controller)
    std::string hint_move, hint_click, hint_scroll;   // what the sticks and the confirm button do (only with a controller)
    // closing in the middle of something asks first; shown over the page while `ask_title` is not empty
    std::string ask_title, ask_name, ask_body, ask_keep, ask_stop;
    bool asking() const { return !ask_title.empty(); }
    bool operator==(const NexusView& o) const;
};

/// What the window tells its owner. All on the UI thread.
class INexusWindowEvents {
public:
    virtual ~INexusWindowEvents() = default;
    virtual void on_address(const std::string& url) = 0;
    /// A download is about to start. False = cancel it; true = write it to *target.
    virtual bool on_download_start(const std::string& url, const std::string& content_disposition, int64_t total, std::filesystem::path* target) = 0;
    virtual void on_download_progress(uint64_t received, int64_t total) = 0;
    virtual void on_download_done(const std::filesystem::path& file) = 0;
    virtual void on_download_interrupted(const std::filesystem::path& file) = 0;
    virtual void on_nxm(const std::string& link) = 0;
    virtual void on_open_external(const std::string& url) = 0;
    virtual void on_open_in_browser() = 0;                 // the footer button
    virtual void on_close() = 0;                           // the footer button, the close button, Esc
    virtual void on_ask(bool /*stop*/) {}                  // the answer to the question in the view: stop, or go on
    virtual void on_failed(const std::string& why) = 0;    // no runtime, it did not start, or the page did not load
};

class INexusWindow {
public:
    virtual ~INexusWindow() = default;
    /// Shows the window (or keeps it). False when it cannot be made at all.
    virtual bool open(const NexusView& view) = 0;
    virtual void navigate(const std::string& url) = 0;
    virtual void set_view(const NexusView& view) = 0;
    /// Hides and destroys the window; safe from inside an event. A download in progress is cancelled.
    virtual void close() = 0;
    virtual bool is_open() const = 0;
    /// The controller belongs to this window while it is open. The left stick moves the player's own pointer, the confirm
    /// button is the mouse button and the right stick the wheel: the player points and clicks, never the program.
    virtual void pad_button(PadButton, bool /*down*/, PadFamily) {}
    virtual void pad_axis(PadAxis, float, PadFamily) {}
    /// Back in front (the player clicked the program behind it).
    virtual void activate() {}
};

using NexusWindowFactory = std::function<std::unique_ptr<INexusWindow>(INexusWindowEvents&)>;

}  // namespace desmm::ui
