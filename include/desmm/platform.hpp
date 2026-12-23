// SPDX-License-Identifier: MIT
// The only platform-specific operations the core needs (Win32 stays inside src/core/platform.cpp and http_winhttp.cpp).
#pragma once

#include <filesystem>
#include <optional>
#include <string>

namespace desmm {

/// Forces a file's contents to stable storage. Returns false on failure.
/// First thing in our programs: DLLs are loaded from System32 and the program's own folder only, never from the current folder,
/// PATH, a mod's folder or a download folder. (Static imports are limited to System32 at link time: /DEPENDENTLOADFLAG.)
void restrict_dll_search();

bool flush_file_to_disk(const std::filesystem::path& file);

/// Environment variable as UTF-8, or empty if unset.
std::string env_get(const char* name);

/// %APPDATA% (Roaming) as UTF-8; falls back to ~/AppData/Roaming.
std::string appdata_dir();
/// %LOCALAPPDATA%.
std::string local_appdata_dir();

/// Whether a process with this image name (e.g. "Soulbrandt.exe") is running.
bool is_process_running(const std::string& image_name);
/// Full path of a running process's image, if one runs and the path can be read (does not start or touch it).
std::optional<std::string> running_process_path(const std::string& image_name);

/// The ProductVersion / FileVersion string from an executable's version resource ("" when none). Reads the file only.
std::string exe_product_version(const std::filesystem::path& exe);

/// The folder holding the running executable.
std::filesystem::path this_executable_dir();

}  // namespace desmm
