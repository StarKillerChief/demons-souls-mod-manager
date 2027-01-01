// SPDX-License-Identifier: MIT
#include "desmm/util.hpp"

#include <mutex>
#include <algorithm>
#include <map>
#include <regex>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <thread>

#include "desmm/platform.hpp"

namespace fs = std::filesystem;

namespace desmm {

std::string url_encode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            o.push_back(char(c));
        } else {
            o.push_back('%');
            o.push_back(hex[c >> 4]);
            o.push_back(hex[c & 15]);
        }
    }
    return o;
}

std::string ascii_lower(std::string_view s) {
    std::string r(s);
    for (char& c : r)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return r;
}

bool is_valid_utf8(std::string_view s) {
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        size_t n;
        uint32_t cp;
        if (c < 0x80) { ++i; continue; }
        else if ((c & 0xE0) == 0xC0) { n = 1; cp = c & 0x1F; }
        else if ((c & 0xF0) == 0xE0) { n = 2; cp = c & 0x0F; }
        else if ((c & 0xF8) == 0xF0) { n = 3; cp = c & 0x07; }
        else return false;
        for (size_t k = 1; k <= n; ++k) {
            if (i + k >= s.size()) return false;
            const unsigned char d = static_cast<unsigned char>(s[i + k]);
            if ((d & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (d & 0x3F);
        }
        if ((n == 1 && cp < 0x80) || (n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000) || cp > 0x10FFFF ||
            (cp >= 0xD800 && cp <= 0xDFFF))
            return false;
        i += n + 1;
    }
    return true;
}

std::string generic_relative(const fs::path& p, const fs::path& root) {
    fs::path rel = p.lexically_relative(root);
    std::string s = path_to_utf8(rel);
    std::replace(s.begin(), s.end(), '\\', '/');
    return s;
}

int compare_ci(std::string_view a, std::string_view b) {
    const std::string la = ascii_lower(a), lb = ascii_lower(b);
    if (la != lb) return la < lb ? -1 : 1;
    if (a == b) return 0;
    return a < b ? -1 : 1;
}

Result<std::string> read_text_file(const fs::path& p, uint64_t max_size) {
    std::error_code ec;
    const uint64_t sz = fs::file_size(p, ec);
    if (ec) return make_error(ErrorCode::IoError, path_to_utf8(p), "A file could not be read.", "Check that it exists.");
    if (sz > max_size) return make_error(ErrorCode::IoError, path_to_utf8(p), "A file is larger than expected.", "");
    std::ifstream f(p, std::ios::binary);
    if (!f) return make_error(ErrorCode::IoError, path_to_utf8(p), "A file could not be opened.", "Check that it is not in use.");
    std::string s(size_t(sz), '\0');
    f.read(s.data(), std::streamsize(sz));
    if (size_t(f.gcount()) != s.size()) return make_error(ErrorCode::IoError, path_to_utf8(p), "A file could not be read completely.", "Try again.");
    return s;
}

Status write_file_atomic(const fs::path& path, std::string_view data) {
    static std::mutex one_at_a_time;   // the temporary file has a fixed name
    std::lock_guard<std::mutex> l(one_at_a_time);
    std::error_code ec;
    if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
    fs::path tmp = path;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return make_error(ErrorCode::IoError, path_to_utf8(path), "A file could not be written.", "Check free disk space and permissions.");
        out.write(data.data(), std::streamsize(data.size()));
        out.flush();
        if (!out) {
            out.close();
            fs::remove(tmp, ec);
            return make_error(ErrorCode::IoError, path_to_utf8(path), "A file could not be written. The disk may be full.", "Free some disk space and try again.");
        }
    }
    flush_file_to_disk(tmp);
    if (auto st = rename_retry(tmp, path); !st.ok()) {
        fs::remove(tmp, ec);
        return st;
    }
    return ok_status();
}

int64_t unix_now() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

namespace {
// days-from-civil and civil-from-days: the public-domain date algorithms, so UTC needs no gmtime.
int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = unsigned(y - era * 400);
    const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + int64_t(doe) - 719468;
}
void civil_from_days(int64_t z, int64_t& y, unsigned& m, unsigned& d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = unsigned(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = int64_t(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2;
}
}  // namespace

std::string format_stamp(int64_t t) {
    const int64_t days = t >= 0 ? t / 86400 : -((-t + 86399) / 86400);
    const int64_t rem = t - days * 86400;
    int64_t y;
    unsigned m, d;
    civil_from_days(days, y, m, d);
    char buf[40];
    std::snprintf(buf, sizeof buf, "%04lld%02u%02u-%02lld%02lld%02lld", (long long)y, m, d, (long long)(rem / 3600), (long long)(rem / 60 % 60), (long long)(rem % 60));
    return buf;
}

std::optional<int64_t> parse_stamp(std::string_view s) {
    if (s.size() != 15 || s[8] != '-') return std::nullopt;
    for (size_t i = 0; i < s.size(); ++i)
        if (i != 8 && (s[i] < '0' || s[i] > '9')) return std::nullopt;
    auto num = [&](size_t a, size_t n) { int v = 0; for (size_t i = a; i < a + n; ++i) v = v * 10 + (s[i] - '0'); return v; };
    const int y = num(0, 4), mo = num(4, 2), d = num(6, 2), h = num(9, 2), mi = num(11, 2), se = num(13, 2);
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || se > 60) return std::nullopt;
    return days_from_civil(y, unsigned(mo), unsigned(d)) * 86400 + h * 3600 + mi * 60 + se;
}

bool valid_mod_name(std::string_view name, std::string* why) {
    auto bad = [&](const char* w) { if (why) *why = w; return false; };
    if (name.empty()) return bad("the name is empty");
    if (name.size() > 120) return bad("the name is too long");
    if (!is_valid_utf8(name)) return bad("the name is not valid text");
    if (name.front() == '.') return bad("the name starts with a dot");
    if (name.back() == '.' || name.back() == ' ') return bad("the name ends with a dot or a space");
    if (name.front() == ' ') return bad("the name starts with a space");
    for (char ch : name) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7F) return bad("the name has control characters");
        if (std::string_view("<>:\"/\\|?*").find(ch) != std::string_view::npos) return bad("the name has a character Windows does not allow in a folder name");
    }
    std::string stem = ascii_lower(name.substr(0, name.find('.')));
    while (!stem.empty() && stem.back() == ' ') stem.pop_back();
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul" ||
        (stem.size() == 4 && (stem.compare(0, 3, "com") == 0 || stem.compare(0, 3, "lpt") == 0) && stem[3] >= '0' && stem[3] <= '9'))
        return bad("the name is a reserved Windows device name");
    return true;
}

std::string mod_title_of_file(std::string_view stem) {
    const std::string s(stem);
    static const std::regex dated(R"(^(.+?) (\d{1,6}) \S+ \d{4}-\d\d-\d\dT\d\d-\d\dZ \S+( \(\d+\))?$)");
    static const std::regex stamped(R"(^(.+?)-(\d{1,6})(-[A-Za-z0-9]+)*-\d{9,11}( \(\d+\))?$)");
    static const std::regex tail(R"(([ _-]+[vV]\.?\d+(\.\d+)*|[ _]+\d+(\.\d+)+|\.(7z|zip|rar))$)");
    std::smatch m;
    if (s.size() > 200 || (!std::regex_match(s, m, dated) && !std::regex_match(s, m, stamped))) return s;
    // files of these mods are named after a tool or one release of theirs
    static const std::map<std::string, const char*> titles = {
        {"32", "Better Archstones"}, {"44", "Storm Ruler Anywhere"}, {"114", "Unisex Armor Simplified"}, {"179", "Customizable Keyboard and Mouse Icons for Demon's Souls"}};
    if (auto t = titles.find(m[2].str()); t != titles.end()) return t->second;
    std::string name = m[1].str();
    for (std::smatch v; std::regex_search(name, v, tail) && v.position(0) > 0;) name.resize(size_t(v.position(0)));
    return name;
}

std::string sanitize_mod_name(std::string_view stem) {
    std::string out;
    for (char ch : stem) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7F || std::string_view("<>:\"/\\|?*").find(ch) != std::string_view::npos) out.push_back(' ');
        else out.push_back(ch);
    }
    if (!is_valid_utf8(out)) out = "Mod";
    while (!out.empty() && (out.back() == '.' || out.back() == ' ')) out.pop_back();
    while (!out.empty() && (out.front() == '.' || out.front() == ' ')) out.erase(out.begin());
    std::string c2;
    for (char ch : out)
        if (!(ch == ' ' && !c2.empty() && c2.back() == ' ')) c2.push_back(ch);
    out = c2;
    if (out.size() > 100) {
        out.resize(100);
        while (!out.empty() && (out.back() == ' ' || (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80)) out.pop_back();
    }
    if (out.empty()) return "Mod";
    if (!valid_mod_name(out)) out += " mod";
    if (!valid_mod_name(out)) out = "Mod";
    return out;
}

std::vector<std::string> subfolder_names(const fs::path& dir) {
    std::vector<std::string> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (it->is_directory(e2)) out.push_back(path_to_utf8(it->path().filename()));
    }
    std::sort(out.begin(), out.end(), [](const std::string& a, const std::string& b) { return compare_ci(a, b) < 0; });
    return out;
}

Status rename_retry(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    for (int i = 0; i < 8; ++i) {
        fs::rename(from, to, ec);
        if (!ec) return ok_status();
        std::this_thread::sleep_for(std::chrono::milliseconds(40 * (i + 1)));
    }
    return make_error(ErrorCode::IoError, path_to_utf8(from), "A file or folder could not be moved into place (" + ec.message() + ").",
                      "Close programs that may be using it (file explorer, antivirus scan) and try again.", {path_to_utf8(to)});
}

bool same_volume(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    const fs::path pa = fs::absolute(a, ec), pb = fs::absolute(b, ec);
    return ascii_lower(path_to_utf8(pa.root_name())) == ascii_lower(path_to_utf8(pb.root_name()));
}

bool path_inside(const fs::path& root, const fs::path& target) {
    const auto r = root.lexically_normal(), t = target.lexically_normal();
    auto ri = r.begin();
    auto ti = t.begin();
    for (; ri != r.end(); ++ri, ++ti) {
        if (ri->empty()) continue;
        if (ti == t.end() || *ti != *ri) return false;
    }
    return true;
}

bool remove_all_quiet(const fs::path& p) {
    std::error_code ec;
    for (int i = 0; i < 4; ++i) {
        fs::remove_all(p, ec);
        if (!fs::exists(p, ec)) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }
    return false;
}

}  // namespace desmm
