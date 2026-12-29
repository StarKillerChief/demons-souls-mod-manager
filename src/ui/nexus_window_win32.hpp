// SPDX-License-Identifier: MIT
// The real Nexus window: a Win32 window with our own header, address line and footer around a WebView2 page. No script
// is ever run in the page, no request is intercepted, host objects and web messages are off.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ui/nexus_window.hpp"
#include "ui/nexus_window_logic.hpp"

struct ICoreWebView2;

namespace desmm::ui {

/// The browser process behind a WebView2 is Microsoft's own signed program. Only in builds with the WebView2 SDK.
bool webview_process_signed(ICoreWebView2* web);

struct NexusWindowOptions {
    std::filesystem::path profile_dir;   // the browser profile of this window only (never Edge's)
    std::filesystem::path fonts_dir;     // Old Standard TT
    void* owner = nullptr;               // the program's window (HWND): this one stays above it
    // Test seams; the defaults are the product's rules.
    bool off_screen = false;             // placed far off the desktop, never activated
    std::function<NavVerdict(const std::string& url, bool user_gesture)> policy;   // null = nexus_navigation_verdict
    std::function<bool(const std::string& url)> download_allowed;                  // null = nexus_download_allowed
    std::function<void(const std::string& line)> log;                              // redacted addresses only
    std::wstring runtime_folder;         // "" = the installed WebView2 runtime
};

/// The class name of the window, to know it when it is the one in front.
inline constexpr wchar_t kNexusWindowClass[] = L"DesmmNexusWindow";

/// Null when the program was built without the WebView2 SDK.
std::unique_ptr<INexusWindow> make_webview_window(INexusWindowEvents& events, NexusWindowOptions options);
/// True when a WebView2 runtime is installed. Nothing is ever downloaded or installed.
bool webview_runtime_available(const std::wstring& runtime_folder = {});
/// Forgets the Nexus sign-in of the window: deletes its browser profile. Only while the window is closed; false when
/// something could not be deleted (the browser process may need a few seconds after closing).
bool clear_nexus_profile(const std::filesystem::path& profile_dir);

/// The window's own parts drawn into a picture (RGBA), the page area filled with `page_note`. For snapshots; no window.
struct ChromeImage {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
    bool fits = true;   // every text had its full room
};
constexpr unsigned char kCardAlpha = 230;   // how much of the card over the page is seen
/// `card`: with the card that says how the controller points and clicks over the page.
ChromeImage render_nexus_chrome(const NexusView& view, const std::string& address, int width, int height, float scale,
                                const std::filesystem::path& fonts_dir, const std::string& page_note, bool card = false);

}  // namespace desmm::ui
