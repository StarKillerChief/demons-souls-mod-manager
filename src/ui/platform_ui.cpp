// SPDX-License-Identifier: MIT
#include "ui/platform_ui.hpp"

#include "desmm/platform.hpp"
#include "desmm/util.hpp"

#include <cstdio>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#  include <shellapi.h>
#  include <psapi.h>
#  include <shlobj.h>
#endif

namespace desmm::ui {

namespace {
bool g_blocked = false;
std::vector<std::string> g_opens;
ShellOpen g_shell = nullptr;   // a test's spy

/// True when the request was only written down (a test run).
[[maybe_unused]] bool recorded(const std::string& what) {
    if (!g_blocked) return false;
    g_opens.push_back(what);
    std::fprintf(stderr, "not opened (test run): %s\n", what.c_str());
    return true;
}
}  // namespace

bool is_test_option(const std::string& arg) { return arg == "--fake-net" || arg == "--snapshot" || arg == "--bench" || arg == "--input-script"; }
void block_external_opens() { g_blocked = true; }
const std::vector<std::string>& external_opens() { return g_opens; }
ShellOpen set_shell_open(ShellOpen spy) {
    const ShellOpen old = g_shell;
    g_shell = spy;
    return old;
}
void reset_external_opens() {
    g_blocked = false;
    g_opens.clear();
}

#ifdef _WIN32

namespace {
/// The one place that calls the shell.
bool shell_open(const wchar_t* file, const wchar_t* params) {
    if (g_shell) return g_shell(file, params);
    return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", file, params, nullptr, SW_SHOWNORMAL)) > 32;
}
}  // namespace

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
    return recorded("folder " + path_to_utf8(folder)) || shell_open(folder.c_str(), nullptr);
}

std::filesystem::path downloads_folder() {
    PWSTR p = nullptr;
    std::filesystem::path out;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &p)) && p) out = p;
    if (p) CoTaskMemFree(p);
    return out;
}

bool reveal_file(const std::filesystem::path& file) {
    const std::wstring arg = L"/select,\"" + file.wstring() + L"\"";
    return recorded("reveal " + path_to_utf8(file)) || shell_open(L"explorer.exe", arg.c_str());
}

bool process_memory(size_t* working_set, size_t* peak_working_set) {
    PROCESS_MEMORY_COUNTERS pmc{};
    if (!GetProcessMemoryInfo(GetCurrentProcess(), &pmc, sizeof pmc)) return false;
    if (working_set) *working_set = pmc.WorkingSetSize;
    if (peak_working_set) *peak_working_set = pmc.PeakWorkingSetSize;
    return true;
}

bool system_animations_enabled() {
    BOOL on = TRUE;
    if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &on, 0)) return true;
    return on != FALSE;
}

bool open_url(const std::string& url) {
    // only https links, with nothing that could pass for another command
    if (url.size() < 9 || url.size() > 2000 || url.compare(0, 8, "https://") != 0 || url.find_first_of(" \t\r\n\"<>^|") != std::string::npos) return false;
    const int n = MultiByteToWideChar(CP_UTF8, 0, url.data(), int(url.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, url.data(), int(url.size()), w.data(), n);
    return recorded("url " + url) || shell_open(w.c_str(), nullptr);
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
std::filesystem::path downloads_folder() { return {}; }
bool reveal_file(const std::filesystem::path&) { return false; }
bool open_url(const std::string&) { return false; }
bool system_animations_enabled() { return true; }
bool process_memory(size_t*, size_t*) { return false; }
SingleInstance::~SingleInstance() = default;
bool SingleInstance::acquire(const std::string&) { return true; }
void raise_other_window(const std::wstring&) {}

#endif

std::filesystem::path default_settings_file() {
    if (const std::string e = env_get("DESMM_SETTINGS"); !e.empty()) return path_from_utf8(e);
    return path_from_utf8(appdata_dir()) / "DemonsSoulsModManager" / "settings.txt";
}

}  // namespace desmm::ui
