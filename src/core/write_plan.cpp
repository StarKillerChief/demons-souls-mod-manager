// SPDX-License-Identifier: MIT
#include "desmm/write_plan.hpp"

#include <cctype>

#include "desmm/util.hpp"
#include "desmm/zip_reader.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace desmm {

namespace {

Diagnostic refuse(const std::string& subject, const std::string& why) {
    return make_error(ErrorCode::ArchiveUnsafePath, subject.substr(0, 120), "Nothing was installed: " + why + ".",
                      "Do not use this package unless you trust where it came from. Your other mods and your game were not touched.");
}

// The folder as Windows knows it (junctions, short names and letter case resolved as far as it exists).
std::string real_key(const fs::path& p) {
    std::error_code ec;
    fs::path r = fs::weakly_canonical(p, ec);
    if (ec) r = fs::absolute(p, ec).lexically_normal();
    std::string s = ascii_lower(path_to_utf8(r.generic_wstring()));
    while (!s.empty() && s.back() == '/') s.pop_back();
    return s;
}

}  // namespace

bool is_short_name_form(std::string_view c) {
    const size_t dot = c.find('.');
    const std::string_view stem = c.substr(0, dot), ext = dot == std::string_view::npos ? std::string_view() : c.substr(dot + 1);
    const size_t tilde = stem.rfind('~');
    if (stem.size() > 8 || ext.size() > 3 || tilde == std::string_view::npos || tilde == 0 || tilde + 1 == stem.size()) return false;
    for (size_t i = tilde + 1; i < stem.size(); ++i)
        if (!std::isdigit(static_cast<unsigned char>(stem[i]))) return false;
    return true;
}

bool is_reparse_point(const fs::path& p) {
#ifdef _WIN32
    const DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
#else
    std::error_code ec;
    return fs::is_symlink(fs::symlink_status(p, ec));
#endif
}

Status check_mod_write(const WriteScope& scope, const std::string& name, const fs::path& source) {
    std::string why;
    if (!valid_mod_name(name, &why) || is_short_name_form(name)) return refuse(name, "\"" + name + "\" cannot be used as a mod's folder name");
    const fs::path target = scope.mods_dir / path_from_utf8(name);
    if (is_reparse_point(target)) return refuse(name, "the folder \"" + name + "\" in the mods folder is a link to another place, and the manager does not write through links");
    const std::string t = real_key(target);
    for (const fs::path& p : scope.off_limits) {
        if (p.empty()) continue;
        const std::string off = real_key(p);
        if (off == t || off.compare(0, t.size() + 1, t + "/") == 0) return refuse(name, "\"" + name + "\" would take the place of a folder that mods may not change");
    }
    if (source.empty()) return ok_status();
    std::error_code ec;
    if (is_reparse_point(source) || !fs::is_directory(source, ec)) return refuse(name, "what was unpacked is not an ordinary folder");
    fs::recursive_directory_iterator it(source, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        const fs::path& p = it->path();
        const std::string rel = path_to_utf8(p.lexically_relative(source).generic_wstring());
        std::error_code e2;
        if (is_reparse_point(p)) return refuse(rel, "\"" + rel.substr(0, 80) + "\" is a link to another place");
        if (!it->is_directory(e2) && !it->is_regular_file(e2)) return refuse(rel, "\"" + rel.substr(0, 80) + "\" is not an ordinary file");
        if (auto bad = check_archive_path(rel, false)) return *bad;
        if (is_short_name_form(path_to_utf8(p.filename()))) return refuse(rel, "\"" + rel.substr(0, 80) + "\" is a short Windows name that could reach another file");
    }
    if (ec) return make_error(ErrorCode::IoError, name, "The unpacked files could not be checked.", "Try again.");
    return ok_status();
}

}  // namespace desmm
