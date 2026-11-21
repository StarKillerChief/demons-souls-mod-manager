// SPDX-License-Identifier: MIT
#include "ui/loc.hpp"

#include <fstream>
#include <sstream>

namespace desmm::ui {

namespace {

void append_utf8(std::string& o, char32_t c) {
    if (c < 0x80) o += static_cast<char>(c);
    else if (c < 0x800) { o += static_cast<char>(0xC0 | (c >> 6)); o += static_cast<char>(0x80 | (c & 0x3F)); }
    else if (c < 0x10000) { o += static_cast<char>(0xE0 | (c >> 12)); o += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); o += static_cast<char>(0x80 | (c & 0x3F)); }
    else { o += static_cast<char>(0xF0 | (c >> 18)); o += static_cast<char>(0x80 | ((c >> 12) & 0x3F)); o += static_cast<char>(0x80 | ((c >> 6) & 0x3F)); o += static_cast<char>(0x80 | (c & 0x3F)); }
}

struct Parser {
    std::string_view s;
    size_t i = 0;
    std::string err;

    void ws() { while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i; }
    bool fail(const char* m) { if (err.empty()) err = std::string(m) + " at byte " + std::to_string(i); return false; }

    bool hex4(unsigned& v) {
        if (i + 4 > s.size()) return fail("truncated \\u escape");
        v = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s[i++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else return fail("bad hex digit");
        }
        return true;
    }

    bool str(std::string& out) {
        if (i >= s.size() || s[i] != '"') return fail("expected string");
        ++i;
        out.clear();
        while (i < s.size()) {
            char c = s[i++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return fail("control character in string");
            if (c != '\\') { out += c; continue; }
            if (i >= s.size()) break;
            char e = s[i++];
            switch (e) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    unsigned v;
                    if (!hex4(v)) return false;
                    if (v >= 0xD800 && v < 0xDC00) {
                        unsigned lo;
                        if (i + 2 > s.size() || s[i] != '\\' || s[i + 1] != 'u') return fail("lone surrogate");
                        i += 2;
                        if (!hex4(lo) || lo < 0xDC00 || lo > 0xDFFF) return fail("bad surrogate pair");
                        v = 0x10000 + ((v - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    append_utf8(out, v);
                    break;
                }
                default: return fail("bad escape");
            }
        }
        return fail("unterminated string");
    }
};

}  // namespace

bool Localizer::load_text(const std::string& lang, std::string_view json, std::string* error) {
    Parser p{json};
    std::map<std::string, std::string> t;
    p.ws();
    if (p.i + 2 < json.size() && static_cast<unsigned char>(json[0]) == 0xEF) p.i = 3;  // UTF-8 BOM
    p.ws();
    auto bad = [&]() { if (error) *error = lang + ": " + p.err; return false; };
    if (p.i >= json.size() || json[p.i] != '{') { p.fail("expected '{'"); return bad(); }
    ++p.i;
    p.ws();
    if (p.i < json.size() && json[p.i] == '}') { ++p.i; tables_[lang] = {}; return true; }
    for (;;) {
        p.ws();
        std::string k, v;
        if (!p.str(k)) return bad();
        p.ws();
        if (p.i >= json.size() || json[p.i] != ':') { p.fail("expected ':'"); return bad(); }
        ++p.i;
        p.ws();
        if (!p.str(v)) return bad();
        if (t.count(k)) { p.fail("duplicate key"); return bad(); }
        t[k] = std::move(v);
        p.ws();
        if (p.i < json.size() && json[p.i] == ',') { ++p.i; continue; }
        if (p.i < json.size() && json[p.i] == '}') { ++p.i; break; }
        p.fail("expected ',' or '}'");
        return bad();
    }
    p.ws();
    if (p.i != json.size()) { p.fail("trailing data"); return bad(); }
    tables_[lang] = std::move(t);
    return true;
}

int Localizer::load_dir(const std::filesystem::path& dir) {
    int n = 0;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        if (!e.is_regular_file() || e.path().extension() != ".json") continue;
        std::ifstream f(e.path(), std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        if (load_text(e.path().stem().string(), ss.str())) ++n;
    }
    return n;
}

std::vector<std::string> Localizer::languages() const {
    std::vector<std::string> r;
    for (const auto& [k, v] : tables_) r.push_back(k);
    return r;
}

bool Localizer::set_language(const std::string& lang) {
    if (!has_language(lang)) return false;
    current_ = lang;
    return true;
}

bool Localizer::has(const std::string& key) const {
    for (const std::string* l : {&current_, &fallback_}) {
        auto t = tables_.find(*l);
        if (t != tables_.end() && t->second.count(key)) return true;
    }
    return false;
}

std::string Localizer::tr(const std::string& key) const { return tr(key, {}); }

std::string Localizer::tr(const std::string& key, const std::vector<std::string>& args) const {
    const std::string* text = nullptr;
    for (const std::string* l : {&current_, &fallback_}) {
        auto t = tables_.find(*l);
        if (t == tables_.end()) continue;
        auto it = t->second.find(key);
        if (it != t->second.end()) { text = &it->second; break; }
    }
    if (!text) {
        missing_.insert(key);
        return "[" + key + "]";
    }
    std::string out;
    for (size_t i = 0; i < text->size(); ++i) {
        char c = (*text)[i];
        if (c == '{') {
            size_t j = i + 1;
            size_t n = 0;
            bool digits = false;
            while (j < text->size() && (*text)[j] >= '0' && (*text)[j] <= '9') { n = n * 10 + ((*text)[j] - '0'); ++j; digits = true; }
            if (digits && j < text->size() && (*text)[j] == '}') {
                out += n < args.size() ? args[n] : std::string("{") + std::to_string(n) + "}";
                i = j;
                continue;
            }
        }
        out += c;
    }
    return pseudo_ ? pseudoize(out) : out;
}

std::string Localizer::pseudoize(const std::string& s) const {
    // Accent the vowels (also proves accented glyph coverage), add ~40% filler, bracket the result.
    std::string o = "[";
    size_t n = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c >= 0x80) { o += s[i]; continue; }
        ++n;
        switch (s[i]) {
            case 'a': o += "\xC3\xA3"; break;  // a tilde
            case 'e': o += "\xC3\xA9"; break;  // e acute
            case 'i': o += "\xC3\xAD"; break;
            case 'o': o += "\xC3\xB5"; break;
            case 'u': o += "\xC3\xBA"; break;
            case 'c': o += "\xC3\xA7"; break;
            default: o += s[i];
        }
    }
    o.append((n * 4 + 5) / 10, '~');
    return o + "]";
}

std::vector<std::string> Localizer::keys(const std::string& lang) const {
    std::vector<std::string> r;
    auto t = tables_.find(lang);
    if (t != tables_.end())
        for (const auto& [k, v] : t->second) r.push_back(k);
    return r;
}

const std::string* Localizer::raw(const std::string& lang, const std::string& key) const {
    auto t = tables_.find(lang);
    if (t == tables_.end()) return nullptr;
    auto it = t->second.find(key);
    return it == t->second.end() ? nullptr : &it->second;
}

std::vector<int> Localizer::placeholders(std::string_view text) {
    std::vector<int> r;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '{') continue;
        size_t j = i + 1;
        int n = 0;
        bool d = false;
        while (j < text.size() && text[j] >= '0' && text[j] <= '9') { n = n * 10 + (text[j] - '0'); ++j; d = true; }
        if (d && j < text.size() && text[j] == '}') { r.push_back(n); i = j; }
    }
    return r;
}

std::vector<char32_t> Localizer::codepoints(std::string_view s) {
    std::vector<char32_t> r;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        if (len == 0 || i + len > s.size()) { r.push_back(0xFFFD); ++i; continue; }
        char32_t cp = len == 1 ? c : (c & (0xFF >> (len + 1)));
        bool ok = true;
        for (int k = 1; k < len; ++k) {
            unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc & 0xC0) != 0x80) { ok = false; break; }
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (!ok) { r.push_back(0xFFFD); ++i; continue; }
        r.push_back(cp);
        i += len;
    }
    return r;
}

}  // namespace desmm::ui
