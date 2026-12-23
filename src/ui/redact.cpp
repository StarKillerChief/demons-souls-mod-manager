// SPDX-License-Identifier: MIT
#include "ui/redact.hpp"

#include <cwctype>
#include <vector>

#include "desmm/platform.hpp"
#include "desmm/util.hpp"

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#endif

namespace desmm::ui {
namespace {

struct Ch {
    char32_t c = 0;           // lower case
    size_t at = 0, size = 0;  // its bytes in the text
};

char32_t lower_of(char32_t c) {
    if (c > 0xFFFF) return c;
#ifdef _WIN32
    return static_cast<char32_t>(reinterpret_cast<uintptr_t>(CharLowerW(reinterpret_cast<LPWSTR>(static_cast<uintptr_t>(c)))));
#else
    return static_cast<char32_t>(std::towlower(static_cast<wint_t>(c)));
#endif
}

std::vector<Ch> decode(const std::string& s) {
    std::vector<Ch> out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const unsigned char b = static_cast<unsigned char>(s[i]);
        size_t n = b < 0x80 ? 1 : (b >> 5) == 6 ? 2 : (b >> 4) == 14 ? 3 : (b >> 3) == 30 ? 4 : 1;
        if (i + n > s.size()) n = 1;
        char32_t c = n == 1 ? b : b & (0xFF >> (n + 1));
        for (size_t k = 1; k < n; ++k) c = (c << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        out.push_back({lower_of(c), i, n});
        i += n;
    }
    return out;
}

bool is_separator(char32_t c) { return c == '\\' || c == '/'; }
bool is_word(char32_t c) { return c > 127 ? lower_of(c) == c : (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z'); }

int hex_of(char32_t c) { return c >= '0' && c <= '9' ? int(c - '0') : c >= 'a' && c <= 'f' ? int(c - 'a') + 10 : -1; }

/// "%xx" at t[j]: the byte, or -1.
int percent_at(const std::vector<Ch>& t, size_t j) {
    if (j + 2 >= t.size() || t[j].c != '%') return -1;
    const int h = hex_of(t[j + 1].c), l = hex_of(t[j + 2].c);
    return h < 0 || l < 0 ? -1 : h * 16 + l;
}

std::string utf8_of(char32_t c) {
    std::string o;
    if (c < 0x80) o += char(c);
    else if (c < 0x800) {
        o += char(0xC0 | (c >> 6));
        o += char(0x80 | (c & 0x3F));
    } else {
        o += char(0xE0 | ((c >> 12) & 0x0F));
        o += char(0x80 | ((c >> 6) & 0x3F));
        o += char(0x80 | (c & 0x3F));
    }
    return o;
}

/// The letter `p` written at t[j] as itself, as \uXXXX (JSON) or as %XX bytes (a file: address). Moves j past it.
bool letter(const std::vector<Ch>& t, size_t& j, char32_t p) {
    if (j >= t.size()) return false;
    if (t[j].c == p) {
        ++j;
        return true;
    }
    size_t k = j;
    while (k < t.size() && t[k].c == '\\') ++k;
    if (k < t.size() && k > 0 && t[k].c == 'u' && t[k - 1].c == '\\' && k + 4 < t.size()) {
        char32_t v = 0;
        for (size_t d = 1; d <= 4; ++d) {
            const int h = hex_of(t[k + d].c);
            if (h < 0) return false;
            v = v * 16 + char32_t(h);
        }
        if (lower_of(v) != p) return false;
        j = k + 5;
        return true;
    }
    if (percent_at(t, j) >= 0) {
        std::string bytes;
        size_t m = j;
        for (size_t n = utf8_of(p).size(); n > 0; --n, m += 3) {
            const int b = percent_at(t, m);
            if (b < 0) return false;
            bytes += char(b);
        }
        if (decode(bytes).size() != 1 || decode(bytes)[0].c != p) return false;
        j = m;
        return true;
    }
    return false;
}

/// How far `pattern` reaches from t[i] (0 = it is not there). A separator in the pattern stands for any run of \ and /.
size_t match(const std::vector<Ch>& t, size_t i, const std::vector<Ch>& pattern) {
    size_t j = i;
    for (size_t p = 0; p < pattern.size(); ++p) {
        if (is_separator(pattern[p].c)) {
            size_t n = 0;
            for (;; ++n) {
                if (j < t.size() && is_separator(t[j].c)) ++j;
                else if (const int b = percent_at(t, j); b == '\\' || b == '/') j += 3;
                else break;
            }
            if (!n) return 0;
        } else if (!letter(t, j, pattern[p].c)) {
            return 0;
        }
    }
    return j - i;
}

struct Rule {
    std::vector<Ch> pattern;
    const char* with;
    bool under_users;   // only as a folder below "Users"
};

bool below_users(const std::vector<Ch>& t, size_t i) {
    size_t j = i;
    while (j > 0 && is_separator(t[j - 1].c)) --j;
    if (j == i || j < 5) return false;
    const char32_t* users = U"users";
    for (size_t k = 0; k < 5; ++k)
        if (t[j - 5 + k].c != users[k]) return false;
    return true;
}

std::string leaf_of(const std::string& path) {
    const size_t s = path.find_last_of("\\/");
    return s == std::string::npos ? std::string() : path.substr(s + 1);
}

}  // namespace

RedactSet redact_set_of_this_pc() {
    RedactSet s;
    s.home = env_get("USERPROFILE");
    s.user = env_get("USERNAME");
#ifdef _WIN32
    if (!s.home.empty()) {
        const std::wstring wide = path_from_utf8(s.home).wstring();
        wchar_t buf[1024];
        const DWORD n = GetShortPathNameW(wide.c_str(), buf, 1024);
        if (n > 0 && n < 1024) s.home_short = path_to_utf8(std::filesystem::path(std::wstring(buf, n)));
        if (s.home_short == s.home) s.home_short.clear();
    }
#endif
    return s;
}

std::string redact_user(std::string text, const RedactSet& set) {
    std::vector<Rule> rules;
    for (const std::string* home : {&set.home, &set.home_short})
        if (home->size() >= 4) rules.push_back({decode(*home), "%USERPROFILE%", false});
    // the name wherever else it stands: another drive, a folder moved out of the profile, a sentence
    for (const std::string& name : {set.user, leaf_of(set.home), leaf_of(set.home_short)}) {
        if (name.empty()) continue;
        const std::string low = ascii_lower(name);
        const bool ordinary = name.size() < 3 || low == "user" || low == "users" || low == "admin" || low == "administrator" || low == "public" || low == "default" || low == "owner" ||
                              low == "home" || low == "mods" || low == "game" || low == "games";
        rules.push_back({decode(name), "%USERNAME%", ordinary});
    }
    if (rules.empty()) return text;
    const std::vector<Ch> t = decode(text);
    std::string out;
    size_t copied = 0;
    for (size_t i = 0; i < t.size();) {
        size_t used = 0;
        for (const Rule& r : rules) {
            const size_t n = match(t, i, r.pattern);
            if (!n || (i + n < t.size() && is_word(t[i + n].c))) continue;
            if (std::string(r.with) == "%USERNAME%" && i > 0 && is_word(t[i - 1].c)) continue;
            if (r.under_users && !below_users(t, i)) continue;
            out.append(text, copied, t[i].at - copied);
            out += r.with;
            copied = t[i + n - 1].at + t[i + n - 1].size;
            used = n;
            break;
        }
        i += used ? used : 1;
    }
    out.append(text, copied, std::string::npos);
    return out;
}

}  // namespace desmm::ui
