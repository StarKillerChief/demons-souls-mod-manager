// SPDX-License-Identifier: MIT
#include "ui/update_service.hpp"

#include <chrono>
#include <thread>

#include "desmm/util.hpp"

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#endif

namespace fs = std::filesystem;

namespace desmm::ui {

#ifdef _WIN32
namespace {

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

/// One argument, quoted the way CommandLineToArgvW reads it back.
std::wstring quoted(const std::wstring& a) {
    std::wstring o = L"\"";
    size_t slashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') {
            ++slashes;
            continue;
        }
        if (c == L'"') o.append(slashes * 2 + 1, L'\\');
        else o.append(slashes, L'\\');
        slashes = 0;
        o += c;
    }
    o.append(slashes * 2, L'\\');
    return o + L"\"";
}

HANDLE spawn(const fs::path& exe, const std::vector<std::string>& args) {
    std::wstring cmd = quoted(exe.wstring());
    for (const std::string& a : args) cmd += L" " + quoted(widen(a));
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, exe.parent_path().c_str(), &si, &pi)) return nullptr;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

}  // namespace

bool start_program(const fs::path& exe, const std::vector<std::string>& args) {
    HANDLE h = spawn(exe, args);
    if (!h) return false;
    CloseHandle(h);
    return true;
}

int run_updater(const fs::path& program_dir, unsigned long wait_pid) {
    // a new program that cannot even load must fail quietly here, not with a Windows box
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
    updates::ApplyHooks hooks;
    // the process handle is taken at once, while the number certainly still means the program that started us
    HANDLE parent = wait_pid ? OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, wait_pid) : nullptr;
    if (parent) {
        wchar_t image[MAX_PATH * 4];
        DWORD n = DWORD(sizeof image / sizeof image[0]);
        std::error_code ec;
        const auto j = updates::read_journal(program_dir);
        if (!QueryFullProcessImageNameW(parent, 0, image, &n) || !j || !fs::equivalent(fs::path(image), program_dir / path_from_utf8(j->exe_name), ec)) {
            CloseHandle(parent);   // not our program: there is nothing of ours to wait for
            parent = nullptr;
        }
    }
    hooks.wait_for_program = [&] { return !parent || WaitForSingleObject(parent, 60000) == WAIT_OBJECT_0; };
    hooks.start_and_confirm = [](const fs::path& exe, const std::vector<std::string>& args, const fs::path& started) {
        HANDLE child = spawn(exe, args);
        if (!child) return false;
        bool ok = false;
        std::error_code ec;
        for (int i = 0; i < 600 && !ok; ++i) {   // up to a minute
            ok = fs::exists(started, ec);
            if (ok || WaitForSingleObject(child, 100) == WAIT_OBJECT_0) break;
        }
        ok = ok || fs::exists(started, ec);
        if (!ok) {   // only the process we started ourselves
            TerminateProcess(child, 1);
            WaitForSingleObject(child, 5000);
        }
        CloseHandle(child);
        return ok;
    };
    hooks.start = [](const fs::path& exe, const std::vector<std::string>& args) { (void)start_program(exe, args); };
    const int rc = updates::apply_update(program_dir, hooks);
    if (parent) CloseHandle(parent);
    return rc;
}
#else
bool start_program(const fs::path&, const std::vector<std::string>&) { return false; }
int run_updater(const fs::path&, unsigned long) { return 2; }
#endif

// --- the real service -----------------------------------------------------------------------------------------------------

CoreUpdates::CoreUpdates(CoreUpdatesOptions options) : opt_(std::move(options)), http_(make_default_http_client()) {}
CoreUpdates::~CoreUpdates() = default;

ReleaseCheck CoreUpdates::check() {
    ReleaseCheck out;
    if (!http_) return out;
    updates::GuardedHttp http(*http_, opt_.server);
    if (auto list = updates::fetch_releases(http, opt_.server, updates::kSoulbrandtRepo); list.ok()) {
        if (auto g = updates::newest_soulbrandt(list.value())) {
            out.game_version = g->version;
            out.game_page = g->page_url;
            out.game_ok = true;
        }
    } else if (opt_.log) opt_.log("update check (Soulbrandt): " + list.error().message);
    auto m = updates::find_manager_update(http, opt_.server, opt_.current_version);
    if (!m.ok()) {
        if (opt_.log) opt_.log("update check (manager): " + m.error().message);
        return out;
    }
    out.manager_ok = true;
    const std::optional<updates::ManagerRelease> found = m.value();
    {
        std::lock_guard<std::mutex> l(mu_);
        release_ = found;
    }
    if (found) {
        out.manager_version = found->manifest.version;
        out.manager_size = found->manifest.size;
        out.notes_en = found->manifest.notes_en;
        out.notes_pt = found->manifest.notes_pt;
        out.manager_page = found->page_url;
    }
    return out;
}

updates::StageResult CoreUpdates::prepare(const UpdateProgress& progress, const std::atomic<bool>* cancel) {
    std::optional<updates::ManagerRelease> release;
    {
        std::lock_guard<std::mutex> l(mu_);
        release = release_;
    }
    if (!release || !http_) return {updates::Fail::Network, "no release to update to"};
    // the updater does not work on a network path (ui/cmdline.hpp): say so now, not after the program has closed
    if (const std::wstring dir = opt_.program_dir.wstring(); dir.size() >= 2 && (dir[0] == L'\\' || dir[0] == L'/') && (dir[1] == L'\\' || dir[1] == L'/'))
        return {updates::Fail::ReadOnly, "the program is on a network path"};
    updates::StageOptions o;
    o.program_dir = opt_.program_dir;
    o.exe_name = path_to_utf8(opt_.exe.filename());
    o.current_version = opt_.current_version;
    auto r = updates::stage_update(*http_, opt_.server, *release, o, progress, cancel);
    if (!r.ok() && opt_.log) opt_.log("update: " + r.detail);
    return r;
}

bool CoreUpdates::apply() {
#ifdef _WIN32
    auto j = updates::read_journal(opt_.program_dir);
    if (!j) return false;
    j->relaunch = opt_.relaunch;
    if (!updates::write_journal(opt_.program_dir, *j)) return false;
    // the updater is a copy of this very program, so it is code we already trust, and it can replace the original
    const fs::path updater = updates::work_dir(opt_.program_dir) / "updater.exe";
    std::error_code ec;
    fs::copy_file(opt_.exe, updater, fs::copy_options::overwrite_existing, ec);
    if (ec) return false;
    const bool ok = start_program(updater, {"--apply-update", path_to_utf8(opt_.program_dir), "--wait-pid", std::to_string(GetCurrentProcessId())});
    if (!ok && opt_.log) opt_.log("update: the updater could not be started");
    return ok;
#else
    return false;
#endif
}

}  // namespace desmm::ui
