// SPDX-License-Identifier: MIT
#include "ui/platform_ui.hpp"

#include "desmm/platform.hpp"
#include "desmm/util.hpp"

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#  include <shellapi.h>
#endif

namespace desmm::ui {

#ifdef _WIN32

bool launch_detached(const std::filesystem::path& exe, const std::filesystem::path& work_dir) {
    std::wstring cmd = L"\"" + exe.wstring() + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, DETACHED_PROCESS, nullptr, work_dir.empty() ? nullptr : work_dir.c_str(), &si, &pi);
    if (!ok) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

bool open_folder(const std::filesystem::path& folder) {
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32;
}

SingleInstance::~SingleInstance() {
    if (handle_) CloseHandle(static_cast<HANDLE>(handle_));
}

bool SingleInstance::acquire(const std::string& name) {
    const std::wstring wname = L"Local\\" + std::wstring(name.begin(), name.end());
    HANDLE h = CreateMutexW(nullptr, TRUE, wname.c_str());
    if (!h) return true;   // cannot tell: do not block the user
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(h);
        return false;
    }
    handle_ = h;
    return true;
}

void raise_other_window(const std::wstring& title) {
    if (HWND w = FindWindowW(nullptr, title.c_str())) {
        if (IsIconic(w)) ShowWindow(w, SW_RESTORE);
        SetForegroundWindow(w);
    }
}

#else

bool launch_detached(const std::filesystem::path&, const std::filesystem::path&) { return false; }
bool open_folder(const std::filesystem::path&) { return false; }
SingleInstance::~SingleInstance() = default;
bool SingleInstance::acquire(const std::string&) { return true; }
void raise_other_window(const std::wstring&) {}

#endif

std::filesystem::path default_settings_file() {
    if (const std::string e = env_get("DESMM_SETTINGS"); !e.empty()) return path_from_utf8(e);
    return path_from_utf8(appdata_dir()) / "DemonsSoulsModManager" / "settings.txt";
}

}  // namespace desmm::ui
