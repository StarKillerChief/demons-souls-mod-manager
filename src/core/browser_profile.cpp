// SPDX-License-Identifier: MIT
// The download window keeps its Nexus sign-in in a browser profile of its own; this removes it. A browser process that
// is still closing can hold files for a few seconds, so it is tried again, and left marked when that is not enough.
#include <chrono>
#include <thread>

#include "desmm/browser_profile.hpp"
#include "desmm/util.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace desmm {

bool is_link(const fs::path& p) {
    std::error_code ec;
#ifdef _WIN32
    const DWORD a = GetFileAttributesW(p.c_str());
    if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT)) return true;
#endif
    return fs::is_symlink(fs::symlink_status(p, ec));
}

fs::path profile_marker(const fs::path& profile_dir) {
    fs::path m = profile_dir;
    m += ".clear";
    return m;
}

namespace {
bool remove_once(const fs::path& dir) {
    std::error_code ec;
#ifdef _WIN32
    if (is_link(dir)) return RemoveDirectoryW(dir.c_str()) || DeleteFileW(dir.c_str());   // the link only, never what it points at
#endif
    fs::remove_all(dir, ec);
    return !ec && !fs::exists(fs::symlink_status(dir, ec));
}
}  // namespace

bool forget_browser_profile(const fs::path& profile_dir, int attempts) {
    if (profile_dir.empty()) return false;
    std::error_code ec;
    const fs::path marker = profile_marker(profile_dir);
    if (!fs::exists(fs::symlink_status(profile_dir, ec))) {
        fs::remove(marker, ec);
        return true;
    }
    for (int i = 0; i < attempts; ++i) {
        if (i) std::this_thread::sleep_for(std::chrono::milliseconds(250));
        if (remove_once(profile_dir)) {
            fs::remove(marker, ec);
            return true;
        }
    }
    (void)write_file_atomic(marker, "the download window's sign-in still has to be removed\n");
    return false;
}

}  // namespace desmm
