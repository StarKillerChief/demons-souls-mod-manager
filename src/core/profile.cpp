// SPDX-License-Identifier: MIT
#include "desmm/profile.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

#include "desmm/sha256.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {

const char* plugin_status_code(PluginStatus s) {
    switch (s) {
        case PluginStatus::NotThere: return "not_there";
        case PluginStatus::NotAllowed: return "not_allowed";
        case PluginStatus::Allowed: return "allowed";
        case PluginStatus::Changed: return "changed";
    }
    return "not_there";
}

namespace {

// ------------------------------------------------------------------------------------------------ a small TOML reader
// What me3's profile needs (docs/143 section 2c): comments, bare / quoted / dotted keys, basic and literal strings,
// booleans, integers, arrays (over several lines too), inline tables, [table] and [[array of tables]].
// Not: multi-line strings, floats, dates. A key given twice or an escape that is not one is an error, as in TOML.

struct TV {
    enum K { Str, Bool, Int, Arr, Tab } k = Tab;
    std::string s;
    bool b = false;
    long long i = 0;
    std::vector<TV> a;
    std::vector<std::pair<std::string, TV>> t;
    const TV* find(const std::string& key) const {
        for (const auto& kv : t)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
    TV* find_mut(const std::string& key) {
        for (auto& kv : t)
            if (kv.first == key) return &kv.second;
        return nullptr;
    }
};

class TomlReader {
public:
    explicit TomlReader(std::string_view text) : s_(text) {}

    bool parse(TV& root, std::string& error) {
        root = TV{};
        TV* cur = &root;
        while (true) {
            skip_blank_lines();
            if (eof()) return true;
            if (peek() == '[') {
                const bool array = s_.substr(p_, 2) == "[[";
                p_ += array ? 2 : 1;
                std::vector<std::string> key;
                if (!parse_key(key)) return fail(error);
                skip_ws();
                if (!expect(array ? "]]" : "]")) return fail(error);
                cur = navigate(root, key, array);
                if (!cur) return fail(error);
            } else {
                std::vector<std::string> key;
                if (!parse_key(key)) return fail(error);
                skip_ws();
                if (!expect("=")) return fail(error);
                skip_ws();
                TV v;
                if (!parse_value(v)) return fail(error);
                TV* tab = cur;
                for (size_t i = 0; i + 1 < key.size(); ++i) {
                    TV* next = tab->find_mut(key[i]);
                    if (!next) {
                        tab->t.push_back({key[i], TV{}});
                        next = &tab->t.back().second;
                    }
                    if (next->k != TV::Tab) return bad("a key is used as a table and as a value", error);
                    tab = next;
                }
                if (tab->find(key.back())) return bad("a key is given twice (" + key.back() + ")", error);
                tab->t.push_back({key.back(), std::move(v)});
            }
            skip_ws();
            if (!eof() && peek() == '#') skip_comment();
            if (!eof() && peek() != '\n' && peek() != '\r') {
                err_ = "something follows a value on the same line";
                return fail(error);
            }
        }
    }

private:
    std::string_view s_;
    size_t p_ = 0;
    std::string err_;

    bool eof() const { return p_ >= s_.size(); }
    char peek() const { return s_[p_]; }
    int line() const {
        int n = 1;
        for (size_t i = 0; i < p_ && i < s_.size(); ++i)
            if (s_[i] == '\n') ++n;
        return n;
    }
    bool fail(std::string& error) {
        error = "line " + std::to_string(line()) + ": " + (err_.empty() ? "not valid TOML" : err_);
        return false;
    }
    bool bad(const std::string& why, std::string& error) {
        err_ = why;
        return fail(error);
    }
    bool expect(const char* lit) {
        const std::string_view l(lit);
        if (s_.substr(p_, l.size()) != l) {
            err_ = std::string("expected '") + lit + "'";
            return false;
        }
        p_ += l.size();
        return true;
    }
    void skip_ws() {
        while (!eof() && (peek() == ' ' || peek() == '\t')) ++p_;
    }
    void skip_comment() {
        while (!eof() && peek() != '\n') ++p_;
    }
    void skip_blank_lines() {
        while (!eof()) {
            const char c = peek();
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++p_;
            else if (c == '#') skip_comment();
            else break;
        }
    }
    static bool bare_char(char c) { return std::isalnum((unsigned char)c) || c == '_' || c == '-'; }

    bool parse_key_part(std::string& out) {
        skip_ws();
        if (eof()) {
            err_ = "a key is missing";
            return false;
        }
        if (peek() == '"') return parse_basic_string(out);
        if (peek() == '\'') return parse_literal_string(out);
        const size_t a = p_;
        while (!eof() && bare_char(peek())) ++p_;
        if (a == p_) {
            err_ = "a key is missing";
            return false;
        }
        out.assign(s_.substr(a, p_ - a));
        return true;
    }
    bool parse_key(std::vector<std::string>& out) {
        while (true) {
            std::string part;
            if (!parse_key_part(part)) return false;
            out.push_back(std::move(part));
            if (out.size() > kMaxDepth) {
                err_ = "it is nested too deeply";
                return false;
            }
            skip_ws();
            if (!eof() && peek() == '.') {
                ++p_;
                continue;
            }
            return true;
        }
    }

    static void put_utf8(std::string& o, unsigned long cp) {
        if (cp < 0x80) o += char(cp);
        else if (cp < 0x800) { o += char(0xC0 | (cp >> 6)); o += char(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { o += char(0xE0 | (cp >> 12)); o += char(0x80 | ((cp >> 6) & 0x3F)); o += char(0x80 | (cp & 0x3F)); }
        else { o += char(0xF0 | (cp >> 18)); o += char(0x80 | ((cp >> 12) & 0x3F)); o += char(0x80 | ((cp >> 6) & 0x3F)); o += char(0x80 | (cp & 0x3F)); }
    }
    bool hex_escape(size_t n, std::string& o) {
        if (p_ + n > s_.size()) {
            err_ = "an escape is cut short";
            return false;
        }
        unsigned long cp = 0;
        for (size_t i = 0; i < n; ++i) {
            const char c = s_[p_ + i];
            if (!std::isxdigit((unsigned char)c)) {
                err_ = "an escape that is not one";
                return false;
            }
            cp = cp * 16 + (unsigned long)(std::isdigit((unsigned char)c) ? c - '0' : (std::tolower(c) - 'a' + 10));
        }
        p_ += n;
        if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            err_ = "an escape that is not a character";
            return false;
        }
        put_utf8(o, cp);
        return true;
    }
    bool parse_basic_string(std::string& out) {
        if (s_.substr(p_, 3) == "\"\"\"") {
            err_ = "multi-line strings are not supported";
            return false;
        }
        ++p_;
        while (true) {
            if (eof() || peek() == '\n') {
                err_ = "a string is not closed";
                return false;
            }
            char c = s_[p_++];
            if (c == '"') return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (eof()) {
                err_ = "an escape is cut short";
                return false;
            }
            c = s_[p_++];
            switch (c) {
                case 'b': out += '\b'; break;
                case 't': out += '\t'; break;
                case 'n': out += '\n'; break;
                case 'f': out += '\f'; break;
                case 'r': out += '\r'; break;
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case 'u': if (!hex_escape(4, out)) return false; break;
                case 'U': if (!hex_escape(8, out)) return false; break;
                default: err_ = std::string("an escape that is not one (\\") + c + ")"; return false;
            }
        }
    }
    bool parse_literal_string(std::string& out) {
        if (s_.substr(p_, 3) == "'''") {
            err_ = "multi-line strings are not supported";
            return false;
        }
        ++p_;
        while (true) {
            if (eof() || peek() == '\n') {
                err_ = "a string is not closed";
                return false;
            }
            const char c = s_[p_++];
            if (c == '\'') return true;
            out += c;
        }
    }

    void skip_array_space() {
        while (!eof()) {
            const char c = peek();
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') ++p_;
            else if (c == '#') skip_comment();
            else break;
        }
    }

    // A file from someone else must not be able to run the parser (or the freeing of what it built) out of stack.
    static constexpr size_t kMaxDepth = 64;
    bool parse_value(TV& v, size_t depth = 0) {
        if (depth > kMaxDepth) {
            err_ = "it is nested too deeply";
            return false;
        }
        if (eof()) {
            err_ = "a value is missing";
            return false;
        }
        const char c = peek();
        if (c == '"') { v.k = TV::Str; return parse_basic_string(v.s); }
        if (c == '\'') { v.k = TV::Str; return parse_literal_string(v.s); }
        if (c == '[') {
            ++p_;
            v.k = TV::Arr;
            while (true) {
                skip_array_space();
                if (eof()) {
                    err_ = "an array is not closed";
                    return false;
                }
                if (peek() == ']') { ++p_; return true; }
                TV e;
                if (!parse_value(e, depth + 1)) return false;
                v.a.push_back(std::move(e));
                skip_array_space();
                if (!eof() && peek() == ',') { ++p_; continue; }
                if (!eof() && peek() == ']') { ++p_; return true; }
                err_ = "an array needs a comma or ]";
                return false;
            }
        }
        if (c == '{') {
            ++p_;
            v.k = TV::Tab;
            skip_ws();
            if (!eof() && peek() == '}') { ++p_; return true; }
            while (true) {
                std::vector<std::string> key;
                if (!parse_key(key)) return false;
                skip_ws();
                if (!expect("=")) return false;
                skip_ws();
                TV e;
                if (!parse_value(e, depth + key.size())) return false;
                TV* tab = &v;
                for (size_t i = 0; i + 1 < key.size(); ++i) {
                    TV* next = tab->find_mut(key[i]);
                    if (!next) {
                        tab->t.push_back({key[i], TV{}});
                        next = &tab->t.back().second;
                    }
                    if (next->k != TV::Tab) { err_ = "a key is used as a table and as a value"; return false; }
                    tab = next;
                }
                if (tab->find(key.back())) { err_ = "a key is given twice (" + key.back() + ")"; return false; }
                tab->t.push_back({key.back(), std::move(e)});
                skip_ws();
                if (!eof() && peek() == ',') { ++p_; skip_ws(); continue; }
                if (!eof() && peek() == '}') { ++p_; return true; }
                err_ = "an inline table needs a comma or }";
                return false;
            }
        }
        // booleans and integers
        const size_t a = p_;
        while (!eof() && peek() != ',' && peek() != ']' && peek() != '}' && peek() != '#' && peek() != '\n' && peek() != '\r' && peek() != ' ' && peek() != '\t') ++p_;
        const std::string word(s_.substr(a, p_ - a));
        if (word == "true" || word == "false") {
            v.k = TV::Bool;
            v.b = word == "true";
            return true;
        }
        size_t i = 0;
        if (i < word.size() && (word[i] == '+' || word[i] == '-')) ++i;
        bool digits = i < word.size();
        long long n = 0;
        for (size_t k = i; k < word.size(); ++k) {
            if (word[k] == '_') continue;
            if (!std::isdigit((unsigned char)word[k])) { digits = false; break; }
            n = n * 10 + (word[k] - '0');
        }
        if (!digits) {
            err_ = "a value this reader does not take (" + word + "): floats, dates and multi-line strings are not used by a profile";
            return false;
        }
        v.k = TV::Int;
        v.i = (!word.empty() && word[0] == '-') ? -n : n;
        return true;
    }

    // [a.b] or [[a.b]]: walks from the root, the last element of an array of tables counts as the table.
    TV* navigate(TV& root, const std::vector<std::string>& key, bool array) {
        TV* cur = &root;
        for (size_t i = 0; i < key.size(); ++i) {
            const bool last = i + 1 == key.size();
            TV* next = cur->find_mut(key[i]);
            if (last && array) {
                if (!next) {
                    TV arr;
                    arr.k = TV::Arr;
                    cur->t.push_back({key[i], std::move(arr)});
                    next = &cur->t.back().second;
                }
                if (next->k != TV::Arr) { err_ = "a name is used as an array of tables and as something else"; return nullptr; }
                next->a.push_back(TV{});
                return &next->a.back();
            }
            if (!next) {
                cur->t.push_back({key[i], TV{}});
                next = &cur->t.back().second;
            } else if (last) {
                err_ = "a table is given twice (" + key[i] + ")";
                return nullptr;
            }
            if (next->k == TV::Arr) {
                if (next->a.empty()) { err_ = "an empty array is used as a table"; return nullptr; }
                next = &next->a.back();
            }
            if (next->k != TV::Tab) { err_ = "a name is used as a table and as a value"; return nullptr; }
            cur = next;
        }
        return cur;
    }
};

// ------------------------------------------------------------------------------------------------------- the profile

std::string str_of(const TV* v) { return v && v->k == TV::Str ? v->s : std::string(); }

// All the arrays of tables named any of `names` (me3 takes [[packages]] and [[package]] alike).
std::vector<const TV*> tables_named(const TV& root, std::initializer_list<const char*> names) {
    std::vector<const TV*> out;
    for (const char* n : names) {
        const TV* v = root.find(n);
        if (!v) continue;
        if (v->k == TV::Arr) {
            for (const TV& e : v->a)
                if (e.k == TV::Tab) out.push_back(&e);
        } else if (v->k == TV::Tab) {
            out.push_back(v);
        }
    }
    return out;
}

std::vector<ProfileDep> deps_of(const TV* v) {
    std::vector<ProfileDep> out;
    if (!v || v->k != TV::Arr) return out;
    for (const TV& e : v->a) {
        ProfileDep d;
        if (e.k == TV::Str) d.id = e.s;
        else if (e.k == TV::Tab) {
            d.id = str_of(e.find("id"));
            if (const TV* o = e.find("optional"); o && o->k == TV::Bool) d.optional = o->b;
        }
        if (!d.id.empty()) out.push_back(std::move(d));
    }
    return out;
}

fs::path resolve_path(const std::string& text, const fs::path& base) {
    fs::path p = path_from_utf8(text);
    if (p.is_relative()) p = base / p;
    return p.lexically_normal();
}

PluginStatus allow_status(const fs::path& allowed_file, const std::string& file_name, const std::string& sha) {
    if (sha.empty()) return PluginStatus::NotThere;
    auto text = read_text_file(allowed_file, 1u << 20);
    if (!text.ok()) return PluginStatus::NotAllowed;
    bool same_name = false;
    size_t pos = 0;
    const std::string& t = text.value();
    while (pos <= t.size()) {
        const size_t nl = t.find('\n', pos);
        std::string line = t.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = nl == std::string::npos ? t.size() + 1 : nl + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        const size_t a = line.find_first_not_of(" \t");
        if (a == std::string::npos || line[a] == '#') continue;
        const size_t b = line.find_first_of(" \t", a);
        if (b == std::string::npos) continue;
        const std::string hash = ascii_lower(line.substr(a, b - a));
        const size_t c = line.find_first_not_of(" \t", b);
        if (c == std::string::npos) continue;
        if (ascii_lower(line.substr(c)) != ascii_lower(file_name)) continue;
        if (hash == sha) return PluginStatus::Allowed;
        same_name = true;
    }
    return same_name ? PluginStatus::Changed : PluginStatus::NotAllowed;
}

bool same_folder(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return fs::equivalent(a, b, ec) && !ec;
}

}  // namespace

Profile read_profile(const fs::path& file, const fs::path& mods_dir, const fs::path& plugins_allowed) {
    Profile pr;
    std::error_code ec;
    if (file.empty() || !fs::is_regular_file(file, ec)) return pr;
    pr.present = true;
    pr.file = file;
    auto no = [&](const char* code, std::string why) {
        pr.why_code = code;
        pr.why_not = std::move(why);
        pr.packages.clear();
        pr.natives.clear();
        return pr;
    };

    auto text = read_text_file(file, 4u << 20);
    if (!text.ok()) return no("unreadable", "it could not be read");
    std::string body = std::move(text.value());
    if (body.size() >= 3 && body.compare(0, 3, "\xEF\xBB\xBF") == 0) body.erase(0, 3);
    if (!is_valid_utf8(body)) return no("not_utf8", "it is not UTF-8");
    TV root;
    std::string terr;
    if (!TomlReader(body).parse(root, terr)) return no("not_toml", "it is not valid TOML (" + terr + ")");

    const TV* version = root.find("profileVersion");
    if (!version || version->k != TV::Str || version->s != "v1") return no("version", "its profileVersion is not \"v1\"");

    // [[supports]]: only other games listed means this is not a profile for Demon's Souls.
    {
        const auto supports = tables_named(root, {"supports", "support"});
        if (!supports.empty()) {
            bool ours = false;
            for (const TV* s : supports) ours = ours || ascii_lower(str_of(s->find("game"))) == "demonssouls";
            if (!ours) return no("other_game", "it lists only other games under [[supports]]");
        }
    }
    static const std::set<std::string> known = {"profileVersion", "supports", "support", "packages", "package", "natives", "native"};
    for (const auto& kv : root.t)
        if (!known.count(kv.first)) pr.ignored_keys.push_back(kv.first);

    const fs::path base = file.parent_path();
    std::vector<ProfilePackage> pk;
    for (const TV* t : tables_named(root, {"packages", "package"})) {
        std::string path = str_of(t->find("path"));
        if (path.empty()) path = str_of(t->find("source"));
        if (path.empty()) return no("no_path", "a package has no path");
        ProfilePackage p;
        p.id = str_of(t->find("id"));
        p.folder = resolve_path(path, base);
        p.key = p.id.empty() ? path_to_utf8(p.folder) : p.id;
        if (const TV* e = t->find("enabled"); e && e->k == TV::Bool) p.enabled = e->b;
        p.load_after = deps_of(t->find("load_after"));
        p.load_before = deps_of(t->find("load_before"));
        pk.push_back(std::move(p));
    }
    // A package whose folder is not there is passed over before the order is worked out.
    {
        std::vector<ProfilePackage> kept;
        for (ProfilePackage& p : pk) {
            if (fs::is_directory(p.folder, ec)) kept.push_back(std::move(p));
            else pr.missing.push_back(p.id.empty() ? path_to_utf8(p.folder) : p.id);
        }
        pk = std::move(kept);
    }
    // The order: the file's, moved by load_after / load_before (a stable topological sort; inferred from the doc's
    // description of me3's steps: a package that must follow another waits for it, otherwise the file's order holds).
    const size_t n = pk.size();
    std::vector<std::vector<size_t>> after(n);   // after[i] = packages that must load after i
    std::vector<size_t> indeg(n, 0);
    auto index_of = [&](const std::string& key) -> int {
        for (size_t i = 0; i < n; ++i)
            if (pk[i].key == key) return int(i);
        return -1;
    };
    for (size_t i = 0; i < n; ++i) {
        for (const ProfileDep& d : pk[i].load_after) {
            const int j = index_of(d.id);
            if (j < 0) {
                if (d.optional) continue;
                return no("dependency", "\"" + pk[i].key + "\" must load after \"" + d.id + "\", which is not in the profile or whose folder is not there");
            }
            after[size_t(j)].push_back(i);
            ++indeg[i];
        }
        for (const ProfileDep& d : pk[i].load_before) {
            const int j = index_of(d.id);
            if (j < 0) {
                if (d.optional) continue;
                return no("dependency", "\"" + pk[i].key + "\" must load before \"" + d.id + "\", which is not in the profile or whose folder is not there");
            }
            after[i].push_back(size_t(j));
            ++indeg[size_t(j)];
        }
    }
    std::vector<ProfilePackage> ordered;
    std::vector<bool> done(n, false);
    for (size_t step = 0; step < n; ++step) {
        size_t pick = n;
        for (size_t i = 0; i < n; ++i)
            if (!done[i] && indeg[i] == 0) { pick = i; break; }
        if (pick == n) return no("circle", "load_after and load_before go round in a circle");
        done[pick] = true;
        for (size_t j : after[pick]) --indeg[j];
        ordered.push_back(pk[pick]);
    }
    // The names the Mods window shows.
    std::map<std::string, int> seen;
    for (ProfilePackage& p : ordered) {
        p.in_mods_dir = !mods_dir.empty() && same_folder(p.folder.parent_path(), mods_dir);
        std::string base_name = path_to_utf8(p.folder.filename());
        if (!p.in_mods_dir && !p.id.empty()) base_name = p.id;
        const int k = ++seen[base_name];
        p.name = k == 1 ? base_name : base_name + " (" + std::to_string(k) + ")";
    }
    pr.packages = std::move(ordered);

    for (const TV* t : tables_named(root, {"natives", "native"})) {
        std::string path = str_of(t->find("path"));
        if (path.empty()) path = str_of(t->find("source"));
        if (path.empty()) continue;
        ProfileNative nat;
        nat.path = path;
        nat.file = resolve_path(path, base);
        nat.file_name = path_to_utf8(nat.file.filename());
        if (fs::is_regular_file(nat.file, ec)) {
            if (auto h = sha256_file(nat.file); h.ok()) nat.sha256 = ascii_lower(h.value());
        }
        nat.status = allow_status(plugins_allowed, nat.file_name, nat.sha256);
        pr.natives.push_back(std::move(nat));
    }
    pr.usable = true;
    return pr;
}

std::vector<OrderEntry> Profile::window_order(const std::vector<std::string>& folders) const {
    std::vector<OrderEntry> out;
    std::set<std::string> named;
    for (auto it = packages.rbegin(); it != packages.rend(); ++it) {
        out.push_back({it->name, it->enabled});
        if (it->in_mods_dir) named.insert(path_to_utf8(it->folder.filename()));
    }
    for (const std::string& f : folders)
        if (!named.count(f)) out.push_back({f, false});
    return out;
}

}  // namespace desmm
