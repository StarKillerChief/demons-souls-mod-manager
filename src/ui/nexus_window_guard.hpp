// SPDX-License-Identifier: MIT
// What has to be true before the download window shows a page that the player signs in to: nobody swapped the browser
// or added arguments to it (WEBVIEW2_* variables, WebView2 policy overrides), the runtime is signed by Microsoft and
// the profile folder is a real folder. Otherwise the window does not start and the normal browser is used. Only reads.
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace desmm::ui {

struct WebViewProbe {
    std::vector<std::wstring> env_names;    // the names of this process's environment variables
    std::vector<std::wstring> app_ids;      // the value names a policy override may use for this program
    /// Whether HKLM (machine) or HKCU has `value` under `key`; an empty `value` asks for the key itself.
    std::function<bool(bool machine, const std::wstring& key, const std::wstring& value)> registry_has;
    std::vector<std::filesystem::path> runtime_dirs;   // the registered WebView2 runtimes
    std::function<bool(const std::filesystem::path& exe)> microsoft_signed;
    std::filesystem::path profile_dir;
};

/// "" when the window may start; else the reason (names only, never a value), for the log.
std::string webview_refusal(const WebViewProbe& probe);
/// What this PC and process really have. `runtime_folder` "" = the installed runtime.
WebViewProbe system_webview_probe(const std::filesystem::path& profile_dir, const std::wstring& runtime_folder);
/// A valid Authenticode signature of "Microsoft Corporation" embedded in the file. No network is used.
bool signed_by_microsoft(const std::filesystem::path& file);
/// The runtime's program inside its folder.
inline constexpr const wchar_t* kWebViewExe = L"msedgewebview2.exe";

}  // namespace desmm::ui
