// SPDX-License-Identifier: MIT
#include "ui/cmdline.hpp"

#include "desmm/util.hpp"

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#endif

namespace fs = std::filesystem;

namespace desmm::ui {
namespace {

/// The registration puts this before the link, so whatever follows it is a link and never an option.
constexpr const char* kLinkMarker = "--nxm-link";

std::string trimmed_link(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && static_cast<unsigned char>(s[a]) <= 32) ++a;
    while (b > a && s[b - 1] == ' ') --b;
    return s.substr(a, b - a);
}

bool looks_like_link(const std::string& s) { return ascii_lower(trimmed_link(s).substr(0, 4)) == "nxm:"; }

bool link_usable(const std::string& s) {
    if (s.size() > 4000) return false;
    for (unsigned char c : s)
        if (c < 32 || c == 127 || c == '"') return false;
    return true;
}

/// The position of the marker or of the first link; v.size() = this start is not about a link.
size_t link_at(const std::vector<std::string>& v) {
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i] == kLinkMarker || looks_like_link(v[i])) return i;
    return v.size();
}

}  // namespace

Args parse_args(const std::vector<std::string>& v) {
    Args a;
    // A start that carries a link comes from outside (a browser, another program): nothing else on its line counts,
    // whatever it looks like.
    if (size_t i = link_at(v); i < v.size()) {
        if (v[i] == kLinkMarker) ++i;
        if (i < v.size() && looks_like_link(v[i]) && link_usable(v[i])) a.opt["--nxm"] = trimmed_link(v[i]);
        return a;
    }
    for (size_t i = 0; i < v.size(); ++i) {
        if (v[i].rfind("--", 0) != 0) continue;
        const std::string key = v[i];
        if (i + 1 < v.size() && v[i + 1].rfind("--", 0) != 0) {
            a.opt[key] = v[i + 1];
            ++i;
        } else {
            a.opt[key] = "1";
        }
    }
    return a;
}

std::vector<std::string> relaunch_args(const std::vector<std::string>& v) {
    std::vector<std::string> out;
    if (link_at(v) < v.size()) return out;
    for (const std::string& s : v)
        if (s != "--after-update" && s != "--update-failed") out.push_back(s);
    return out;
}

std::optional<fs::path> updater_program_dir(const fs::path& self_exe, const std::string& argument) {
#ifdef _WIN32
    auto network = [](const std::wstring& s) { return s.size() >= 2 && (s[0] == L'\\' || s[0] == L'/') && (s[1] == L'\\' || s[1] == L'/'); };
    auto same = [](const std::wstring& a, const std::wstring& b) { return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL; };
    auto plain = [](const fs::path& p) {
        std::wstring s = p.lexically_normal().wstring();
        while (s.size() > 3 && s.back() == L'\\') s.pop_back();
        return s;
    };
    // Lexical checks only: a network path must not even be looked at.
    const fs::path work = self_exe.parent_path(), program = work.parent_path();
    if (network(self_exe.wstring()) || program.empty()) return std::nullopt;
    if (!same(self_exe.filename().wstring(), L"updater.exe") || !same(work.filename().wstring(), L".update")) return std::nullopt;
    const fs::path asked = path_from_utf8(argument);
    if (argument.empty() || network(asked.wstring()) || !same(plain(asked), plain(program))) return std::nullopt;
    return program;
#else
    (void)self_exe;
    (void)argument;
    return std::nullopt;
#endif
}

}  // namespace desmm::ui
