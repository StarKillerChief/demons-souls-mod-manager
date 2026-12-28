// SPDX-License-Identifier: MIT
// A YouTube video inside the program's own window, over the viewer's picture. The app talks to this interface; tests give it a
// fake, the real one is WebView2 (video_player_win32.cpp).
#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>

namespace desmm::ui {

/// What the player tells its owner, on the UI thread. None may destroy the player from inside the call.
struct VideoEvents {
    std::function<void(const std::string& why)> failed;      // it cannot play here (no WebView2, no network, the video does not allow it)
    std::function<void()> closed;                            // Esc was pressed while the video had the keyboard
    std::function<void(const std::string& url)> open_external;   // the player pressed a link of the video (its title, YouTube's logo)
};

class IVideoPlayer {
public:
    virtual ~IVideoPlayer() = default;
    virtual void set_bounds(int x, int y, int w, int h) = 0;   // pixels, inside the program's window
    virtual void toggle_pause() = 0;
};

using VideoPlayerFactory = std::function<std::unique_ptr<IVideoPlayer>(const std::string& youtube_id, VideoEvents events)>;

/// The only things the player's own page loads: YouTube's player. (The page itself is ours, written to the program's folder.)
bool video_frame_allowed(const std::string& url);
/// A link of the video that may open in the browser: https on YouTube only.
bool video_link_allowed(const std::string& url);
/// Our page around YouTube's official embedded player ("" when the id is not one).
std::string video_page_html(const std::string& youtube_id, bool muted = false);

/// YouTube's player says 101 or 150 when the owner of a video does not allow it outside YouTube.
bool video_refused_by_owner(const std::string& why);

/// `parent` = the program's HWND. Null when this build or this PC cannot (no WebView2).
std::unique_ptr<IVideoPlayer> make_video_player(void* parent, const std::filesystem::path& dir, const std::string& youtube_id, VideoEvents events, std::function<void(const std::string&)> log, bool muted = false);

}  // namespace desmm::ui
