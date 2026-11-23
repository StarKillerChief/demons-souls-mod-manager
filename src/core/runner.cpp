// SPDX-License-Identifier: MIT
#include "desmm/runner.hpp"

#include <algorithm>
#include <cwchar>
#include <deque>

#include "desmm/util.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace desmm {

#ifdef _WIN32
namespace {

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

// The CommandLineToArgvW rules, in reverse.
std::wstring quote_arg(const std::wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos) return a;
    std::wstring o = L"\"";
    for (size_t i = 0; i < a.size(); ++i) {
        size_t slashes = 0;
        while (i < a.size() && a[i] == L'\\') {
            ++slashes;
            ++i;
        }
        if (i == a.size()) {
            o.append(slashes * 2, L'\\');
            break;
        }
        if (a[i] == L'"') {
            o.append(slashes * 2 + 1, L'\\');
            o.push_back(L'"');
        } else {
            o.append(slashes, L'\\');
            o.push_back(a[i]);
        }
    }
    o.push_back(L'"');
    return o;
}

std::string from_output(const std::string& bytes) { return is_valid_utf8(bytes) ? bytes : std::string(); }

class WinRunner final : public IProcessRunner {
public:
    Result<ProcessResult> run(const ProcessSpec& spec, const std::function<void(const std::string&)>& on_line, const std::atomic<bool>* cancel) override {
        auto fail = [&](const std::string& what) {
            return Result<ProcessResult>(make_error(ErrorCode::IoError, path_to_utf8(spec.exe), what, "Try again. If it keeps failing, use Report a problem."));
        };
        SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
        HANDLE rd = nullptr, wr = nullptr;
        if (!CreatePipe(&rd, &wr, &sa, 0)) return fail("A helper program could not be started (no pipe).");
        SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
        HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);

        std::wstring cmd = quote_arg(spec.exe.wstring());
        for (const auto& a : spec.args) cmd += L" " + quote_arg(widen(a));

        // the environment: ours plus the additions, as one block
        std::wstring block;
        if (LPWCH env = GetEnvironmentStringsW()) {
            for (const wchar_t* p = env; *p; p += wcslen(p) + 1) {
                const std::wstring entry = p;
                const size_t eq = entry.find(L'=', 1);
                bool replaced = false;
                for (const auto& kv : spec.env)
                    if (eq != std::wstring::npos && _wcsicmp(entry.substr(0, eq).c_str(), widen(kv.first).c_str()) == 0) replaced = true;
                if (!replaced) block += entry + L'\0';
            }
            FreeEnvironmentStringsW(env);
        }
        for (const auto& kv : spec.env) block += widen(kv.first) + L"=" + widen(kv.second) + L'\0';
        block += L'\0';

        STARTUPINFOW si{};
        si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
        si.wShowWindow = SW_HIDE;
        si.hStdInput = nul != INVALID_HANDLE_VALUE ? nul : nullptr;
        si.hStdOutput = wr;
        si.hStdError = wr;
        PROCESS_INFORMATION pi{};
        const std::wstring cwd = spec.cwd.wstring();
        std::vector<wchar_t> cmdline(cmd.begin(), cmd.end());
        cmdline.push_back(L'\0');
        HANDLE job = CreateJobObjectW(nullptr, nullptr);
        if (job) {
            JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
            li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
            SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof li);
        }
        const BOOL ok = CreateProcessW(spec.exe.wstring().c_str(), cmdline.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED, block.data(),
                                       cwd.empty() ? nullptr : cwd.c_str(), &si, &pi);
        CloseHandle(wr);
        if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
        if (!ok) {
            CloseHandle(rd);
            if (job) CloseHandle(job);
            return fail("The helper program could not be started.");
        }
        if (job) AssignProcessToJobObject(job, pi.hProcess);
        ResumeThread(pi.hThread);

        ProcessResult res;
        std::string pending;
        auto emit = [&](const std::string& line) {
            const std::string l = from_output(line);
            if (l.empty()) return;
            res.tail.push_back(l);
            if (res.tail.size() > 12) res.tail.erase(res.tail.begin());
            if (on_line) on_line(l);
        };
        bool cancelled = false;
        for (;;) {
            DWORD avail = 0;
            if (!PeekNamedPipe(rd, nullptr, 0, nullptr, &avail, nullptr)) break;   // the writer closed: it is done
            if (avail) {
                char buf[4096];
                DWORD got = 0;
                if (!ReadFile(rd, buf, DWORD(std::min<size_t>(sizeof buf, avail)), &got, nullptr) || got == 0) break;
                pending.append(buf, got);
                size_t nl;
                while ((nl = pending.find('\n')) != std::string::npos) {
                    std::string line = pending.substr(0, nl);
                    pending.erase(0, nl + 1);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    emit(line);
                }
                continue;
            }
            if (cancel && cancel->load(std::memory_order_relaxed)) {
                cancelled = true;
                TerminateProcess(pi.hProcess, 1);
                break;
            }
            if (WaitForSingleObject(pi.hProcess, 25) == WAIT_OBJECT_0) {
                // drain whatever is left, then stop
                DWORD more = 0;
                if (!PeekNamedPipe(rd, nullptr, 0, nullptr, &more, nullptr) || more == 0) break;
            }
        }
        if (!pending.empty()) emit(pending);
        WaitForSingleObject(pi.hProcess, cancelled ? 5000 : INFINITE);
        DWORD code = 0;
        GetExitCodeProcess(pi.hProcess, &code);
        CloseHandle(rd);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (job) CloseHandle(job);
        if (cancelled) return make_error(ErrorCode::Cancelled, path_to_utf8(spec.exe), "Cancelled.", "");
        res.exit_code = int(code);
        return res;
    }
};

}  // namespace

std::unique_ptr<IProcessRunner> make_default_process_runner() { return std::make_unique<WinRunner>(); }
#else
std::unique_ptr<IProcessRunner> make_default_process_runner() { return nullptr; }
#endif

}  // namespace desmm
