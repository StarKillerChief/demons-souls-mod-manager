// SPDX-License-Identifier: MIT
// The few operating system calls the window needs that SDL does not cover.
#pragma once

#include <filesystem>
#include <string>

namespace desmm::ui {

/// Starts a program detached (the game), with its own folder as the working directory. False on failure.
bool launch_detached(const std::filesystem::path& exe, const std::filesystem::path& work_dir);
/// Opens a folder in the file manager.
bool open_folder(const std::filesystem::path& folder);
/// The working set of this process, in bytes (now and at its peak). False when the system will not say.
bool process_memory(size_t* working_set, size_t* peak_working_set);
/// The user's Downloads folder (the system's own answer); empty when it cannot be found. Only read.
std::filesystem::path downloads_folder();
/// Shows a file selected in the file manager. False on failure.
bool reveal_file(const std::filesystem::path& file);
/// False when the player turned "Show animations in Windows" off (the reduced-motion setting); true when on or unknown.
bool system_animations_enabled();
/// Opens an https link in the default browser. Anything that is not https is refused (false).
bool open_url(const std::string& url);

/// Only one window per user. Returns true if this process is the first; false if another one owns it (it was then asked
/// to come to the front). `name` identifies the app. Never blocks.
class SingleInstance {
public:
    SingleInstance() = default;
    ~SingleInstance();
    SingleInstance(const SingleInstance&) = delete;
    SingleInstance& operator=(const SingleInstance&) = delete;
    bool acquire(const std::string& name);

private:
    void* handle_ = nullptr;
};

/// Brings the other window of this app to the front (by its title). Best effort.
void raise_other_window(const std::wstring& title);

/// The app's own settings file: --settings, DESMM_SETTINGS, or %APPDATA%\DemonsSoulsModManager\settings.txt.
std::filesystem::path default_settings_file();

}  // namespace desmm::ui
