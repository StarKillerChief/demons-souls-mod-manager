// SPDX-License-Identifier: MIT
#include "desmm/platform.hpp"

#include <cstdlib>
#include <cwchar>
#include <mutex>

#include "desmm/util.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <tlhelp32.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace desmm {

namespace {
std::mutex g_probe_mutex;
std::function<bool(const std::string&)> g_probe;   // set by ScopedProcessProbe (tests) only

std::function<bool(const std::string&)> process_probe() {
    std::lock_guard<std::mutex> lock(g_probe_mutex);
    return g_probe;
}
}  // namespace

ScopedProcessProbe::ScopedProcessProbe(std::function<bool(const std::string&)> running) {
    std::lock_guard<std::mutex> lock(g_probe_mutex);
    before_ = g_probe;
    g_probe = std::move(running);
}

ScopedProcessProbe::~ScopedProcessProbe() {
    std::lock_guard<std::mutex> lock(g_probe_mutex);
    g_probe = std::move(before_);
}

#ifdef _WIN32
namespace {
std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}
std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}
bool iequals(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), int(a.size()), b.c_str(), int(b.size()), TRUE) == CSTR_EQUAL;
}
}  // namespace

void restrict_dll_search() {
#ifdef _WIN32
    SetDllDirectoryW(L"");
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_APPLICATION_DIR);
#endif
}

bool flush_file_to_disk(const fs::path& file) {
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    const bool ok = FlushFileBuffers(h) != 0;
    CloseHandle(h);
    return ok;
}

std::string env_get(const char* name) {
    const std::wstring wn = widen(name);
    DWORD n = GetEnvironmentVariableW(wn.c_str(), nullptr, 0);
    if (n == 0) return {};
    std::wstring v(n, L'\0');
    n = GetEnvironmentVariableW(wn.c_str(), v.data(), n);
    v.resize(n);
    return narrow(v);
}

bool is_process_running(const std::string& image_name) {
    if (const auto probe = process_probe()) return probe(image_name);
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof pe;
    bool found = false;
    const std::wstring want = widen(image_name);
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        if (iequals(pe.szExeFile, want)) { found = true; break; }
    }
    CloseHandle(snap);
    return found;
}

std::optional<std::string> running_process_path(const std::string& image_name) {
    if (process_probe()) return std::nullopt;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return std::nullopt;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof pe;
    std::optional<std::string> result;
    const std::wstring want = widen(image_name);
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !result; ok = Process32NextW(snap, &pe)) {
        if (!iequals(pe.szExeFile, want)) continue;
        HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        if (!ph) continue;
        wchar_t buf[MAX_PATH * 4];
        DWORD n = DWORD(sizeof buf / sizeof buf[0]);
        if (QueryFullProcessImageNameW(ph, 0, buf, &n)) result = narrow(std::wstring(buf, n));
        CloseHandle(ph);
    }
    CloseHandle(snap);
    return result;
}

std::vector<std::string> running_process_paths(const std::string& image_name) {
    if (const auto probe = process_probe()) return probe(image_name) ? std::vector<std::string>{std::string()} : std::vector<std::string>();
    std::vector<std::string> out;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return out;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof pe;
    const std::wstring want = widen(image_name);
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        if (!iequals(pe.szExeFile, want)) continue;
        std::string path;
        if (HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID)) {
            wchar_t buf[MAX_PATH * 4];
            DWORD n = DWORD(sizeof buf / sizeof buf[0]);
            if (QueryFullProcessImageNameW(ph, 0, buf, &n)) path = narrow(std::wstring(buf, n));
            CloseHandle(ph);
        }
        out.push_back(std::move(path));
    }
    CloseHandle(snap);
    return out;
}

std::string exe_product_version(const fs::path& exe) {
    DWORD handle = 0;
    const DWORD size = GetFileVersionInfoSizeW(exe.c_str(), &handle);
    if (size == 0) return {};
    std::string data(size, '\0');
    if (!GetFileVersionInfoW(exe.c_str(), 0, size, data.data())) return {};
    struct LangCp { WORD lang, cp; };
    LangCp* tr = nullptr;
    UINT len = 0;
    std::wstring base = L"\\StringFileInfo\\040904b0\\";
    if (VerQueryValueW(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<LPVOID*>(&tr), &len) && tr && len >= sizeof(LangCp)) {
        wchar_t b[64];
        std::swprintf(b, 64, L"\\StringFileInfo\\%04x%04x\\", unsigned(tr->lang), unsigned(tr->cp));
        base = b;
    }
    for (const wchar_t* key : {L"ProductVersion", L"FileVersion"}) {
        wchar_t* val = nullptr;
        UINT vl = 0;
        if (VerQueryValueW(data.data(), (base + key).c_str(), reinterpret_cast<LPVOID*>(&val), &vl) && val && vl > 1)
            return narrow(std::wstring(val, wcsnlen(val, vl)));
    }
    return {};
}

fs::path this_executable_dir() {
    wchar_t buf[MAX_PATH * 4];
    const DWORD n = GetModuleFileNameW(nullptr, buf, DWORD(sizeof buf / sizeof buf[0]));
    if (n == 0) return {};
    return fs::path(std::wstring(buf, n)).parent_path();
}
#else
bool flush_file_to_disk(const fs::path& file) {
    int fd = ::open(file.c_str(), O_RDONLY);
    if (fd < 0) return false;
    const bool ok = ::fsync(fd) == 0;
    ::close(fd);
    return ok;
}
std::string env_get(const char* name) { const char* v = std::getenv(name); return v ? v : ""; }
bool is_process_running(const std::string& image_name) {
    const auto probe = process_probe();
    return probe && probe(image_name);
}
std::optional<std::string> running_process_path(const std::string&) { return std::nullopt; }
std::vector<std::string> running_process_paths(const std::string& image_name) {
    return is_process_running(image_name) ? std::vector<std::string>{std::string()} : std::vector<std::string>();
}
std::string exe_product_version(const fs::path&) { return {}; }
fs::path this_executable_dir() { return {}; }
#endif

std::string appdata_dir() {
    std::string a = env_get("APPDATA");
    if (!a.empty()) return a;
    std::string home = env_get("USERPROFILE");
    if (home.empty()) home = env_get("HOME");
    return home.empty() ? std::string() : path_to_utf8(fs::path(path_from_utf8(home)) / "AppData" / "Roaming");
}

std::string local_appdata_dir() {
    std::string a = env_get("LOCALAPPDATA");
    if (!a.empty()) return a;
    std::string home = env_get("USERPROFILE");
    if (home.empty()) home = env_get("HOME");
    return home.empty() ? std::string() : path_to_utf8(fs::path(path_from_utf8(home)) / "AppData" / "Local");
}

}  // namespace desmm
