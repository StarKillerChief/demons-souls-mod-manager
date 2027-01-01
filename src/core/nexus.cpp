// SPDX-License-Identifier: MIT
// The Nexus Mods client: parsers, disk cache, rate limits, downloads links. See nexus.hpp and docs/nexus.md.
#include "desmm/nexus.hpp"
#include "desmm/nexus_oauth.hpp"

#include "desmm/media.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <set>
#include <thread>

#include "desmm/json.hpp"
#include "desmm/sha256.hpp"
#include "desmm/zip_reader.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {
namespace {

int64_t num_of(const Json* j) {
    if (!j) return 0;
    if (j->type == Json::Type::Number) return j->is_integer ? j->integer : int64_t(j->number);
    if (j->is_string()) {
        char* end = nullptr;
        const long long v = std::strtoll(j->string.c_str(), &end, 10);
        return end && end != j->string.c_str() ? v : 0;
    }
    return 0;
}

int64_t num(const Json& j, std::string_view key) { return num_of(j.get(key)); }

std::string trim_copy(std::string s) {
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    size_t i = 0;
    while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
    return s.substr(i);
}

bool ends_with_ci(const std::string& s, const char* tail) {
    const std::string l = ascii_lower(s), t = tail;
    return l.size() >= t.size() && l.compare(l.size() - t.size(), t.size(), t) == 0;
}

// days since 1970-01-01 of a civil date (Howard Hinnant's algorithm)
int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = unsigned(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + int64_t(doe) - 719468;
}

// "2019-02-01T12:00:00+00:00" / "2019-02-02 00:00:00 +0000" / "2019-02-01T12:00:00Z" -> unix seconds, 0 when it does not parse
int64_t parse_iso_utc(const std::string& s) {
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0;
    if (std::sscanf(s.c_str(), "%d-%d-%d%*[T ]%d:%d:%d", &y, &mo, &d, &h, &mi, &se) != 6) return 0;
    if (y < 1970 || mo < 1 || mo > 12 || d < 1 || d > 31) return 0;
    int64_t t = days_from_civil(y, unsigned(mo), unsigned(d)) * 86400 + h * 3600 + mi * 60 + se;
    // a numeric offset after the time: +hh:mm / +hhmm / -hh:mm
    const size_t tpos = s.find_first_of("T ");
    if (tpos != std::string::npos) {
        const size_t sign = s.find_first_of("+-", tpos + 1);
        if (sign != std::string::npos) {
            int oh = 0, om = 0;
            if (std::sscanf(s.c_str() + sign + 1, "%2d:%2d", &oh, &om) == 2 || std::sscanf(s.c_str() + sign + 1, "%2d%2d", &oh, &om) == 2) {
                const int64_t off = oh * 3600 + om * 60;
                t += s[sign] == '+' ? -off : off;
            }
        }
    }
    return t;
}

NexusModSummary summary_of(const Json& m) {
    NexusModSummary s;
    s.mod_id = num(m, "game_scoped_id");
    s.name = m.str("name");
    s.summary = m.str("summary");
    s.version = m.str("version");
    if (const Json* a = m.get("author"); a && a->is_object()) s.author = a->str("name");
    else s.author = m.str("author");
    if (const Json* c = m.get("category"); c && c->is_object()) s.category = c->str("name");
    s.thumbnail_url = m.str("thumbnail_url");
    s.endorsements = uint64_t(num(m, "endorsements"));
    s.downloads = uint64_t(num(m, "downloads"));
    s.size_kb = uint64_t(num(m, "file_size_kilobytes"));
    s.created_at = m.str("created_at");
    s.updated_at = m.str("updated_at");
    s.adult = m.bool_or("adult");
    s.supports_manager = m.bool_or("supports_vortex");
    return s;
}

Diagnostic bad_answer(const std::string& what) {
    return make_error(ErrorCode::NexusBadAnswer, "nexus", "Nexus's answer (" + what + ") could not be understood.", "Try again later.");
}

// Nexus hands out the CDN address with the file's own name in it, and older files have spaces, apostrophes or accents in the name
// ("Royal HUD-57-1-5-2-1745425010.rar"). Browsers fix such an address up silently; our validator (rightly) refuses a raw space, so
// the characters that cannot appear in a URL are percent-encoded first. Everything already encoded stays as it is.
std::string encode_uri(const std::string& in) {
    size_t b = 0, e = in.size();
    while (b < e && (unsigned char)in[b] <= 0x20) ++b;
    while (e > b && (unsigned char)in[e - 1] <= 0x20) --e;
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (size_t i = b; i < e; ++i) {
        const unsigned char c = (unsigned char)in[i];
        if (c <= 0x20 || c >= 0x7F || std::strchr("\"<>\\^`{|}", c)) {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        } else {
            out += char(c);
        }
    }
    return out;
}

}  // namespace

// ------------------------------------------------------------------------------------------------------- text helpers

std::string markup_to_text(const std::string& whole) {
    // what a page says is somebody else's: no more than this is read, and every search below ends close by
    size_t take = std::min<size_t>(whole.size(), 200000);
    while (take > 0 && take < whole.size() && (static_cast<unsigned char>(whole[take]) & 0xC0) == 0x80) --take;   // never half a letter
    const std::string in = whole.substr(0, take);
    const auto closing_near = [&](char end, size_t from) {
        for (size_t k = from; k < in.size() && k - from <= 300; ++k)
            if (in[k] == end) return k;
        return std::string::npos;
    };
    std::string low;                       // made once, when a tag needs it
    std::set<std::string> never_closed;    // tags whose end is nowhere ahead: looked for once
    std::string out;
    out.reserve(in.size());
    auto starts_ci = [&](size_t i, const char* w) {
        const size_t n = std::char_traits<char>::length(w);
        if (i + n > in.size()) return false;
        for (size_t k = 0; k < n; ++k)
            if (std::tolower((unsigned char)in[i + k]) != w[k]) return false;
        return true;
    };
    size_t i = 0;
    while (i < in.size()) {
        const char c = in[i];
        if (c == '[') {
            const size_t close = closing_near(']', i + 1);
            if (close != std::string::npos && close - i <= 300 && close > i + 1) {
                std::string tag = in.substr(i + 1, close - i - 1);
                const bool closing = tag[0] == '/';
                std::string name = ascii_lower(closing ? tag.substr(1) : tag);
                name = name.substr(0, name.find_first_of("= "));
                const bool looks_like_tag = !name.empty() && (name == "*" || std::all_of(name.begin(), name.end(), [](char x) { return std::isalnum((unsigned char)x) != 0; }));
                if (looks_like_tag) {
                    static const char* skipped[] = {"img", "youtube", "video", "spoiler_dummy"};
                    bool skip = false;
                    for (const char* s : skipped) skip = skip || name == s;
                    if (!closing && skip) {
                        const std::string endtag = "[/" + name + "]";
                        if (low.empty()) low = ascii_lower(in);
                        const size_t e = never_closed.count(name) ? std::string::npos : low.find(endtag, close);
                        if (e == std::string::npos) never_closed.insert(name);
                        i = e == std::string::npos ? close + 1 : e + endtag.size();
                        continue;
                    }
                    if (name == "*" || name == "li") out += "\n- ";
                    else if (name == "br" || name == "line" || (closing && (name == "list" || name == "quote" || name == "spoiler" || name == "code" || name == "heading" || name == "center"))) out += "\n";
                    i = close + 1;
                    continue;
                }
            }
        } else if (c == '<') {
            const size_t close = closing_near('>', i + 1);
            if (close != std::string::npos && close - i <= 300 && close > i + 1 && (std::isalpha((unsigned char)in[i + 1]) || in[i + 1] == '/')) {
                if (starts_ci(i, "<br") || starts_ci(i, "</p") || starts_ci(i, "</div") || starts_ci(i, "</h") || starts_ci(i, "</ul") || starts_ci(i, "</ol")) out += "\n";
                else if (starts_ci(i, "<li")) out += "\n- ";
                i = close + 1;
                continue;
            }
        } else if (c == '&') {
            struct E { const char* name; const char* text; };
            static const E ents[] = {{"&amp;", "&"}, {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&#39;", "'"}, {"&apos;", "'"}, {"&nbsp;", " "}};
            bool done = false;
            for (const E& e : ents)
                if (in.compare(i, std::char_traits<char>::length(e.name), e.name) == 0) {
                    out += e.text;
                    i += std::char_traits<char>::length(e.name);
                    done = true;
                    break;
                }
            if (done) continue;
            // numeric ones: &#92; and &#x5C;
            if (in.compare(i, 2, "&#") == 0) {
                const bool hex = i + 2 < in.size() && (in[i + 2] == 'x' || in[i + 2] == 'X');
                const size_t b = i + (hex ? 3 : 2);
                size_t e = b;
                while (e < in.size() && e - b < 7 && (hex ? std::isxdigit((unsigned char)in[e]) : std::isdigit((unsigned char)in[e]))) ++e;
                if (e > b && e < in.size() && in[e] == ';') {
                    const unsigned long cp = std::stoul(in.substr(b, e - b), nullptr, hex ? 16 : 10);
                    if (cp >= 0x20 && cp <= 0x10FFFF && !(cp >= 0xD800 && cp <= 0xDFFF) && cp != 0x7F) {
                        if (cp < 0x80) out.push_back(char(cp));
                        else if (cp < 0x800) out += {char(0xC0 | (cp >> 6)), char(0x80 | (cp & 0x3F))};
                        else if (cp < 0x10000) out += {char(0xE0 | (cp >> 12)), char(0x80 | ((cp >> 6) & 0x3F)), char(0x80 | (cp & 0x3F))};
                        else out += {char(0xF0 | (cp >> 18)), char(0x80 | ((cp >> 12) & 0x3F)), char(0x80 | ((cp >> 6) & 0x3F)), char(0x80 | (cp & 0x3F))};
                    }
                    i = e + 1;
                    continue;
                }
            }
        } else if (c == '\r') {
            ++i;
            continue;
        }
        out.push_back(c);
        ++i;
    }
    // tidy: no more than one blank line in a row, no trailing blanks
    std::string tidy;
    int newlines = 0;
    for (char c : out) {
        if (c == '\n') {
            if (++newlines <= 2) tidy.push_back(c);
        } else {
            if (c == ' ' && (tidy.empty() || tidy.back() == '\n') && newlines > 0) continue;
            newlines = 0;
            tidy.push_back(c);
        }
    }
    return trim_copy(tidy);
}

bool plausible_nexus_key(const std::string& key) {
    if (key.size() < 8 || key.size() > 512) return false;
    for (unsigned char c : key)
        if (c <= 32 || c >= 127) return false;
    return true;
}

// -------------------------------------------------------------------------------------------------------------- nxm links

Result<NxmLink> parse_nxm_link(const std::string& text) {
    auto bad = [&](const std::string& why) {
        return make_error(ErrorCode::InvalidArgument, "nxm", "That Nexus link is not one this program can use (" + why + ").", "Click \"Mod Manager Download\" on the mod's file again.");
    };
    std::string s = trim_copy(text);
    if (s.size() > 2000) return bad("too long");
    if (ascii_lower(s.substr(0, 6)) != "nxm://") return bad("not an nxm link");
    for (unsigned char c : s)
        if (c < 33 || c == 127 || c == '"') return bad("it has a space, a quote or a control character");
    s = s.substr(6);
    std::string query;
    if (const size_t q = s.find('?'); q != std::string::npos) {
        query = s.substr(q + 1);
        s = s.substr(0, q);
    }
    if (const size_t h = query.find('#'); h != std::string::npos) query = query.substr(0, h);
    if (const size_t h = s.find('#'); h != std::string::npos) s = s.substr(0, h);
    while (!s.empty() && s.back() == '/') s.pop_back();
    const size_t slash = s.find('/');
    if (slash == std::string::npos || slash == 0 || slash > 60) return bad("no game");
    NxmLink l;
    l.game = ascii_lower(s.substr(0, slash));
    for (char c : l.game)
        if (!(std::isalnum((unsigned char)c) || c == '_' || c == '-')) return bad("the game name is odd");
    int64_t mod = 0, file = 0;
    char tail = 0;
    const std::string path = s.substr(slash);
    if (std::sscanf(path.c_str(), "/mods/%lld/files/%lld%c", reinterpret_cast<long long*>(&mod), reinterpret_cast<long long*>(&file), &tail) != 2 || mod <= 0 || file <= 0)
        return bad("it is not a link to a mod file");
    l.mod_id = mod;
    l.file_id = file;
    size_t pos = 0;
    while (pos < query.size()) {
        size_t amp = query.find('&', pos);
        if (amp == std::string::npos) amp = query.size();
        const std::string kv = query.substr(pos, amp - pos);
        pos = amp + 1;
        const size_t eq = kv.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = kv.substr(0, eq), v = kv.substr(eq + 1);
        if (k == "key") {
            if (v.empty() || v.size() > 200) return bad("the key is not valid");
            for (unsigned char c : v)
                if (!(std::isalnum(c) || c == '-' || c == '_')) return bad("the key is not valid");
            l.key = v;
        } else if (k == "expires" || k == "user_id") {
            if (v.empty() || v.size() > 12 || !std::all_of(v.begin(), v.end(), [](char c) { return c >= '0' && c <= '9'; })) return bad(k + " is not a number");
            (k == "expires" ? l.expires : l.user_id) = std::atoll(v.c_str());
        }
    }
    return l;
}

std::string nexus_mod_page(int64_t mod_id, int64_t file_id) {
    std::string u = std::string("https://www.nexusmods.com/") + kNexusGameDomain + "/mods/" + std::to_string(mod_id);
    if (file_id > 0) u += "?tab=files&file_id=" + std::to_string(file_id);
    return u;
}

std::optional<int64_t> parse_nexus_mod_url(const std::string& text) {
    const std::string s = trim_copy(text);
    if (s.empty() || s.size() > 500) return std::nullopt;
    if (std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; })) {
        const long long v = std::atoll(s.c_str());
        return v > 0 && s.size() <= 10 ? std::optional<int64_t>(v) : std::nullopt;
    }
    const std::string l = ascii_lower(s);
    size_t at = std::string::npos;
    for (const char* prefix : {"https://www.nexusmods.com/", "https://nexusmods.com/", "http://www.nexusmods.com/", "www.nexusmods.com/", "nexusmods.com/"}) {
        const std::string p = prefix;
        if (l.compare(0, p.size(), p) == 0) {
            at = p.size();
            break;
        }
    }
    if (at == std::string::npos) return std::nullopt;
    const std::string rest = l.substr(at);
    const std::string head = std::string(kNexusGameDomain) + "/mods/";
    if (rest.compare(0, head.size(), head) != 0) return std::nullopt;
    size_t i = head.size();
    size_t j = i;
    while (j < rest.size() && rest[j] >= '0' && rest[j] <= '9') ++j;
    if (j == i || j - i > 10) return std::nullopt;
    if (j < rest.size() && rest[j] != '/' && rest[j] != '?' && rest[j] != '#') return std::nullopt;
    return int64_t(std::atoll(rest.substr(i, j - i).c_str()));
}

int64_t guess_mod_id_from_file_name(const std::string& file_name) {
    // <name>-<mod id>-<v1>-<v2>...-<timestamp>.<ext>: the mod id is the first all-digit part after a name part, followed by
    // at least one more digit part (the version) and the 10-digit upload time.
    std::string stem = file_name;
    if (const size_t dot = stem.rfind('.'); dot != std::string::npos) stem = stem.substr(0, dot);
    std::vector<std::string> parts;
    size_t pos = 0;
    while (pos <= stem.size()) {
        size_t d = stem.find('-', pos);
        if (d == std::string::npos) d = stem.size();
        parts.push_back(stem.substr(pos, d - pos));
        pos = d + 1;
    }
    auto digits = [](const std::string& p) { return !p.empty() && std::all_of(p.begin(), p.end(), [](char c) { return c >= '0' && c <= '9'; }); };
    if (parts.size() < 4 || !digits(parts.back()) || parts.back().size() < 9) return 0;
    for (size_t i = 1; i + 2 < parts.size(); ++i)
        if (digits(parts[i]) && digits(parts[i + 1]) && parts[i].size() <= 9) return std::atoll(parts[i].c_str());
    return 0;
}

// -------------------------------------------------------------------------------------------------------------- parsers

Result<NexusSearchPage> parse_nexus_search(const std::string& json) {
    auto j = Json::parse(json);
    if (!j.ok() || !j->is_object()) return bad_answer("search");
    const Json* data = j->get("data");
    const Json* mods = data ? data->get("mods") : nullptr;
    if (!mods || !mods->is_array()) return bad_answer("search");
    NexusSearchPage p;
    for (const Json& m : mods->array) {
        if (!m.is_object()) continue;
        NexusModSummary s = summary_of(m);
        if (s.mod_id <= 0 || s.name.empty()) continue;
        p.mods.push_back(std::move(s));
    }
    if (const Json* meta = j->get("meta"); meta && meta->is_object()) {
        p.page = int(num(*meta, "page"));
        p.page_size = int(num(*meta, "page_size"));
        p.total = num(*meta, "total_count");
    }
    return p;
}

Result<NexusModDetail> parse_nexus_mod(const std::string& json) {
    auto j = Json::parse(json);
    if (!j.ok() || !j->is_object()) return bad_answer("mod");
    const Json* d = j->get("data");
    if (!d || !d->is_object()) return bad_answer("mod");
    NexusModDetail m;
    m.info.mod_id = num(*d, "game_scoped_id");
    m.info.name = d->str("name");
    m.info.version = d->str("version");
    m.info.author = d->str("author");
    if (m.info.author.empty())
        if (const Json* u = d->get("uploader"); u && u->is_object()) m.info.author = u->str("name");
    if (const Json* c = d->get("category"); c && c->is_object()) m.info.category = c->str("name");
    if (const Json* st = d->get("stats"); st && st->is_object()) {
        m.info.downloads = uint64_t(num(*st, "downloads"));
        m.info.endorsements = uint64_t(num(*st, "endorsements"));
    }
    m.info.adult = d->bool_or("adult_content");
    if (const Json* pi = d->get("primary_image"); pi && pi->is_object()) m.info.thumbnail_url = !pi->str("large_thumbnail_url").empty() ? pi->str("large_thumbnail_url") : pi->str("thumbnail_url");
    if (const Json* g = d->get("gallery_images"); g && g->is_array())
        for (const Json& e : g->array)
            if (e.is_object() && !e.str("thumbnail_url").empty() && m.gallery.size() < 24) m.gallery.push_back({e.str("thumbnail_url"), e.str("large_thumbnail_url"), e.str("title")});
    if (const Json* mf = d->get("main_file_version"); mf && mf->is_object()) m.info.supports_manager = mf->bool_or("supports_mod_managers");
    if (m.info.mod_id <= 0 || m.info.name.empty()) return bad_answer("mod");
    const std::string raw = d->str("description");
    m.raw_description = raw.substr(0, 60000);
    m.description = markup_to_text(raw);
    if (m.description.size() > 6000) {
        m.description.resize(6000);
        while (!m.description.empty() && (static_cast<unsigned char>(m.description.back()) & 0xC0) == 0x80) m.description.pop_back();
        m.description += "...";
    }
    m.page_url = nexus_mod_page(m.info.mod_id);
    return m;
}

Result<NexusFileList> parse_nexus_files(const std::string& json) {
    auto j = Json::parse(json);
    if (!j.ok() || !j->is_object()) return bad_answer("files");
    const Json* files = j->get("files");
    if (!files || !files->is_array()) return bad_answer("files");
    NexusFileList out;
    for (const Json& f : files->array) {
        if (!f.is_object()) continue;
        NexusFile x;
        x.file_id = num(f, "file_id");
        if (x.file_id <= 0)
            if (const Json* id = f.get("id"); id && id->is_array() && !id->array.empty()) x.file_id = num_of(&id->array[0]);
        if (x.file_id <= 0) continue;
        x.name = f.str("name");
        x.file_name = f.str("file_name");
        x.version = !f.str("version").empty() ? f.str("version") : f.str("mod_version");
        x.category = ascii_lower(f.str("category_name"));
        if (x.category.empty()) x.category = "miscellaneous";
        x.description = markup_to_text(f.str("description"));
        x.primary = f.bool_or("is_primary");
        x.size_bytes = uint64_t(num(f, "size_in_bytes"));
        if (!x.size_bytes) {   // large files often come with size_in_bytes null or 0: only the rounded KB is known, so allow for the rounding
            const uint64_t kb = uint64_t(num(f, "size_kb"));
            x.size_bytes = kb * 1024;
            x.size_slack = x.size_bytes ? 1024 : 0;
        }
        x.uploaded = num(f, "uploaded_timestamp");
        x.can_open = x.file_name.empty() || archive_name_openable(x.file_name);
        if (x.name.empty()) x.name = x.file_name;
        out.files.push_back(std::move(x));
    }
    if (const Json* u = j->get("file_updates"); u && u->is_array())
        for (const Json& e : u->array)
            if (e.is_object() && num(e, "old_file_id") > 0 && num(e, "new_file_id") > 0) out.updates.emplace_back(num(e, "old_file_id"), num(e, "new_file_id"));
    return out;
}

Result<NexusUser> parse_nexus_user(const std::string& json) {
    auto j = Json::parse(json);
    if (!j.ok() || !j->is_object() || !j->get("name")) return bad_answer("account");
    NexusUser u;
    u.id = num(j.value(), "user_id");
    u.name = j->str("name");
    u.premium = j->bool_or("is_premium");
    u.supporter = j->bool_or("is_supporter");
    return u;
}

int64_t NexusFileList::latest_of(int64_t file_id) const {
    int64_t cur = file_id;
    for (int hops = 0; hops < 64; ++hops) {
        int64_t next = 0;
        for (const auto& [o, n] : updates)
            if (o == cur) next = n;
        if (!next || next == cur) break;
        cur = next;
    }
    return cur;
}

const NexusFile* NexusFileList::find(int64_t file_id) const {
    for (const auto& f : files)
        if (f.file_id == file_id) return &f;
    return nullptr;
}

// ----------------------------------------------------------------------------------------------------------- the client

NexusClient::NexusClient(NexusClientOptions options) : o_(std::move(options)) {}

int64_t NexusClient::now() const { return o_.clock ? o_.clock() : unix_now(); }

bool NexusClient::available() const {
    if (!session().empty()) return true;
    std::lock_guard<std::mutex> lock(mu_);
    if (key_cache_) return !key_cache_->empty();
    if (!o_.keys) return false;
    auto k = o_.keys->load();
    return k.ok() && !k.value().empty();
}

NexusSession NexusClient::session() const {
    std::lock_guard<std::mutex> lock(mu_);
    if (session_) return *session_;
    session_ = NexusSession{};
    if (o_.sessions && o_.oauth.usable())
        if (auto text = o_.sessions->load(); text.ok() && !text->empty())
            if (auto s = NexusSession::from_json(text.value()); s.ok()) session_ = s.value();
    return *session_;
}

bool NexusClient::through_website() const { return !session().empty(); }

Result<std::string> NexusClient::bearer(const std::string& refused) {
    // one renewal at a time: a refresh token works once, and a second use of it ends the session
    std::lock_guard<std::mutex> only_one(renew_mu_);
    NexusSession s = session();
    const auto good = [&] { return !s.access.empty() && s.access != refused && s.expires_at > now() + 60; };
    if (s.empty() || good()) return s.access;
    // another copy of the program may have renewed it meanwhile
    if (o_.sessions)
        if (auto text = o_.sessions->load(); text.ok() && !text->empty())
            if (auto saved = NexusSession::from_json(text.value()); saved.ok() && saved->refresh != s.refresh) {
                std::lock_guard<std::mutex> lock(mu_);
                if (session_ && session_->refresh == s.refresh) session_ = s = saved.value();
            }
    if (good()) return s.access;
    if (!o_.http) return make_error(ErrorCode::NetworkError, "nexus", "This build has no way to reach the internet.", "");
    auto fresh = oauth_refresh(*o_.http, o_.oauth, o_.app_version, s, now());
    if (!fresh.ok() && fresh.error().code == ErrorCode::NexusSignInRequired && o_.sessions)   // refused because another copy used the token first?
        if (auto text = o_.sessions->load(); text.ok() && !text->empty())
            if (auto saved = NexusSession::from_json(text.value()); saved.ok() && saved->refresh != s.refresh) {
                std::lock_guard<std::mutex> lock(mu_);
                if (session_ && session_->refresh == s.refresh) {
                    session_ = saved.value();
                    return saved->access;
                }
            }
    std::unique_lock<std::mutex> lock(mu_);
    const bool still_ours = session_ && session_->refresh == s.refresh;   // not signed out, and not signed in again, meanwhile
    if (!fresh.ok()) {
        if (still_ours && fresh.error().code == ErrorCode::NexusSignInRequired) {   // ended on the website: signed out here too
            session_ = NexusSession{};
            user_.reset();
            if (o_.sessions) (void)o_.sessions->clear();
        }
        return fresh.error();
    }
    if (!still_ours) {
        lock.unlock();
        oauth_revoke(*o_.http, o_.oauth, o_.app_version, fresh.value());
        return make_error(ErrorCode::NexusSignInRequired, "nexus", "Sign in to Nexus first.", "Sign in to Nexus again.");
    }
    session_ = fresh.value();
    if (o_.sessions) (void)o_.sessions->save(fresh->to_json());   // not saved = signed in until the program closes
    return fresh->access;
}

Result<std::string> NexusClient::key() {
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (key_cache_ && !key_cache_->empty()) return *key_cache_;
    }
    if (!o_.keys) return std::string();
    auto k = o_.keys->load();
    if (!k.ok()) return k.error();
    std::lock_guard<std::mutex> lock(mu_);
    key_cache_ = k.value();
    return k.value();
}

NexusRate NexusClient::rate() const {
    std::lock_guard<std::mutex> lock(mu_);
    return rate_;
}

std::optional<NexusUser> NexusClient::user() const {
    std::lock_guard<std::mutex> lock(mu_);
    return user_;
}

void NexusClient::note_headers(const HttpHead& head) {
    auto ival = [&](const char* name, int* out) {
        const std::string v = head.header(name);
        if (!v.empty() && std::all_of(v.begin(), v.end(), [](char c) { return c >= '0' && c <= '9'; })) *out = std::atoi(v.c_str());
    };
    std::lock_guard<std::mutex> lock(mu_);
    ival("x-rl-hourly-limit", &rate_.hourly_limit);
    ival("x-rl-hourly-remaining", &rate_.hourly_remaining);
    ival("x-rl-daily-limit", &rate_.daily_limit);
    ival("x-rl-daily-remaining", &rate_.daily_remaining);
    if (const int64_t reset = parse_iso_utc(head.header("x-rl-hourly-reset")); reset > 0) rate_.hourly_reset = reset;
    if (rate_.hourly_remaining == 0) {
        rate_.blocked_until = std::max(rate_.blocked_until, rate_.hourly_reset > now() ? rate_.hourly_reset : now() + 60);
    }
}

Diagnostic NexusClient::rate_error(int64_t wait) const {
    const std::string mins = wait >= 90 ? std::to_string((wait + 59) / 60) + " minutes" : std::to_string(std::max<int64_t>(wait, 1)) + " seconds";
    return make_error(ErrorCode::NexusRateLimited, "nexus", "Nexus asked this program to slow down. Try again in about " + mins + ".",
                      "Wait a little and try again. Nexus limits how many requests one account can make.", {std::to_string(wait)});
}

fs::path NexusClient::cache_file(const Call& c) const {
    if (o_.cache_dir.empty()) return {};
    return o_.cache_dir / "api" / path_from_utf8(sha256_hex(c.method + "\n" + c.url + "\n" + c.body + (c.send_key ? "\nk" : "\nn")).substr(0, 40) + ".json");
}

bool NexusClient::read_cache(const Call& c, int64_t max_age, Reply* out) const {
    const fs::path f = cache_file(c);
    if (f.empty()) return false;
    auto text = read_text_file(f, 8u << 20);
    if (!text.ok()) return false;
    auto j = Json::parse(text.value(), 8u << 20);
    if (!j.ok() || !j->is_object()) return false;
    const int64_t t = j->int_or("t");
    if (max_age >= 0 && now() - t > max_age) return false;
    out->status = int(j->int_or("status", 200));
    out->body = j->str("body");
    out->from_cache = true;
    return !out->body.empty();
}

void NexusClient::write_cache(const Call& c, const Reply& r) const {
    const fs::path f = cache_file(c);
    if (f.empty()) return;
    std::error_code ec;
    fs::create_directories(f.parent_path(), ec);
    Json j = Json::object_();
    j.set("t", now());
    j.set("status", r.status);
    j.set("body", r.body);
    (void)write_file_atomic(f, j.dump());
}

void NexusClient::clear_cache() {
    if (o_.cache_dir.empty()) return;
    remove_all_quiet(o_.cache_dir / "api");
}

Result<NexusClient::Reply> NexusClient::call(const Call& c) {
    if (auto st = validate_url(c.url, o_.url_policy); !st.ok()) return st.error();
    std::string apikey, token;
    const bool website = c.send_key && !c.key_only && !session().empty();
    if (c.send_key && !website) {
        auto k = key();
        if (!k.ok()) return k.error();
        apikey = k.value();
        if (c.need_key && apikey.empty())
            return make_error(ErrorCode::NexusSignInRequired, "nexus", "Sign in to Nexus first.", "Open \"Sign in to Nexus\".");
    }
    Reply cached;
    const bool cacheable = c.ttl > 0 && !cache_file(c).empty();
    if (cacheable && read_cache(c, c.ttl, &cached)) return cached;

    auto stale_or = [&](Diagnostic why) -> Result<Reply> {
        Reply r;
        if (cacheable && read_cache(c, -1, &r)) {
            r.stale = true;
            return r;
        }
        return why;
    };
    int64_t blocked_for = 0;
    bool low_budget = false;
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (rate_.hourly_reset > 0 && now() >= rate_.hourly_reset) {   // a new hour: what we knew about the old one is stale
            rate_.hourly_remaining = -1;
            rate_.hourly_reset = 0;
        }
        if (rate_.blocked_until > now()) blocked_for = rate_.blocked_until - now();
        low_budget = !c.essential && ((rate_.hourly_remaining >= 0 && rate_.hourly_remaining < 5) || (rate_.daily_remaining >= 0 && rate_.daily_remaining < 5));
    }
    if (website) {   // only now: what is saved on this PC needs no session, and no internet
        auto b = bearer();
        if (!b.ok() && b.error().code == ErrorCode::NexusSignInRequired) return b.error();
        if (!b.ok() && c.need_key) return stale_or(b.error());
        if (b.ok()) token = b.value();
        if (token.empty() && c.need_key) return make_error(ErrorCode::NexusSignInRequired, "nexus", "Sign in to Nexus first.", "Sign in to Nexus again.");
    }
    if (blocked_for > 0) return stale_or(rate_error(blocked_for));
    if (low_budget) return stale_or(rate_error(60));

    IHttpClient* http = o_.http;
    if (!http) return make_error(ErrorCode::NetworkError, "nexus", "This build has no way to reach the internet.", "");
    bool waited_once = false, renewed = false;
    for (;;) {
        // keep a polite gap between two requests
        {
            const int64_t t = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
            int64_t gap = 0;
            {
                std::lock_guard<std::mutex> lock(mu_);
                gap = last_request_ms_ ? o_.min_gap_ms - (t - last_request_ms_) : 0;
                last_request_ms_ = t + std::max<int64_t>(gap, 0);
            }
            if (gap > 0) {
                if (o_.sleep) o_.sleep(int(gap));
                else std::this_thread::sleep_for(std::chrono::milliseconds(gap));
            }
        }
        HttpRequest rq;
        rq.url = c.url;
        rq.method = c.method;
        rq.body = c.body;
        rq.timeout_ms = o_.timeout_ms;
        rq.headers = nexus_headers(o_.app_version);
        rq.headers.emplace_back("User-Agent", "DemonsSoulsModManager/" + o_.app_version + " (Windows)");
        rq.headers.emplace_back("Accept", "application/json");
        if (c.method == "POST") rq.headers.emplace_back("Content-Type", "application/json");
        if (!token.empty()) {
            rq.headers.emplace_back("Authorization", "Bearer " + token);
            rq.no_redirect = true;
        } else if (c.send_key && !apikey.empty()) {
            rq.headers.emplace_back("apikey", apikey);
            rq.no_redirect = true;
        }
        Reply r;
        HttpHead head;
        HttpCallbacks cb;
        cb.on_head = [&](const HttpHead& h) {
            head = h;
            r.status = h.status;
            return true;
        };
        cb.on_data = [&](const void* d, size_t n) {
            r.body.append(static_cast<const char*>(d), n);
            return r.body.size() < (16u << 20);
        };
        Status st = http->get(rq, cb);
        if (!st.ok()) return stale_or(st.error());
        note_headers(head);

        if (r.status == 429) {
            int64_t wait = 60;
            {
                std::lock_guard<std::mutex> lock(mu_);
                const int64_t hourly = parse_iso_utc(head.header("x-rl-hourly-reset")), daily = parse_iso_utc(head.header("x-rl-daily-reset"));
                int64_t until = 0;
                if (rate_.hourly_remaining == 0 && hourly > now()) until = hourly;
                else if (rate_.daily_remaining == 0 && daily > now()) until = daily;
                else until = now() + 60;
                rate_.blocked_until = until;
                wait = until - now();
            }
            if (!waited_once && wait <= o_.max_wait_seconds) {
                waited_once = true;
                if (o_.sleep) o_.sleep(int(wait * 1000));
                else std::this_thread::sleep_for(std::chrono::seconds(wait));
                std::lock_guard<std::mutex> lock(mu_);
                rate_.blocked_until = 0;
                rate_.hourly_remaining = -1;
                continue;
            }
            return stale_or(rate_error(wait));
        }
        if (r.status == 401 && !token.empty()) {   // ended before its time: renewed once, then asked again
            if (renewed) return make_error(ErrorCode::NexusSignInRequired, "nexus", "Nexus did not accept the sign-in.", "Sign in to Nexus again.");
            renewed = true;
            auto b = bearer(token);
            if (!b.ok()) return b.error();
            if (b->empty()) return make_error(ErrorCode::NexusSignInRequired, "nexus", "Sign in to Nexus first.", "Sign in to Nexus again.");
            token = b.value();
            continue;
        }
        if (r.status == 401 || (r.status == 403 && c.send_key && c.need_key && r.body.find("apikey") != std::string::npos))
            return make_error(ErrorCode::NexusSignInRequired, "nexus", "Nexus did not accept your key.", "Sign in again with your personal key.");
        if (rq.no_redirect && r.status >= 300 && r.status < 400)
            return stale_or(make_error(ErrorCode::HttpStatus, "nexus", "Nexus sent the request somewhere else, and that is not followed while your key is in it.", "Try again later."));
        if (r.status >= 500) return stale_or(make_error(ErrorCode::HttpStatus, "nexus", "Nexus is having trouble right now (error " + std::to_string(r.status) + ").", "Try again in a few minutes."));
        if (r.status == 200 && cacheable) write_cache(c, r);
        return r;
    }
}

Result<NexusUser> NexusClient::validate() { return validate_with(false); }

Result<NexusUser> NexusClient::validate_with(bool key_only) {
    Call c;
    c.key_only = key_only;
    c.url = o_.v1_base + "/users/validate.json";
    c.send_key = c.need_key = c.essential = true;
    auto r = call(c);
    if (!r.ok()) return r.error();
    const NexusSession s = key_only ? NexusSession{} : session();
    if (r->status != 200 && s.empty()) return make_error(ErrorCode::NexusSignInRequired, "nexus", "Nexus did not accept your key.", "Sign in again with your personal key.");
    auto u = r->status == 200 ? parse_nexus_user(r->body) : Result<NexusUser>(user_from_access_token(s.access));
    if (!u.ok()) return u.error();
    std::lock_guard<std::mutex> lock(mu_);
    user_ = u.value();
    return u;
}

Result<NexusUser> NexusClient::sign_in(const std::string& candidate) {
    const std::string k = trim_copy(candidate);
    if (!plausible_nexus_key(k))
        return make_error(ErrorCode::NexusSignInRequired, "nexus", "That does not look like a Nexus personal key.", "Copy the whole key from nexusmods.com/settings/api-keys (Personal API Key) and paste it again.");
    if (!o_.keys) return make_error(ErrorCode::Unsupported, "nexus", "This build cannot keep a key safely.", "");
    {
        std::lock_guard<std::mutex> lock(mu_);
        key_cache_ = k;   // used by validate(); put back below when it fails
    }
    auto prior = o_.keys->load();
    auto u = validate_with(true);
    if (!u.ok()) {
        std::lock_guard<std::mutex> lock(mu_);
        key_cache_ = prior.ok() ? std::optional<std::string>(prior.value()) : std::nullopt;
        user_.reset();
        if (u.error().code == ErrorCode::NexusSignInRequired)
            return make_error(ErrorCode::NexusSignInRequired, "nexus", "Nexus did not accept that key.", "Check that you copied the whole Personal API Key and that it was not revoked.");
        return u.error();
    }
    if (auto st = o_.keys->save(k); !st.ok()) {
        std::lock_guard<std::mutex> lock(mu_);
        key_cache_ = prior.ok() ? std::optional<std::string>(prior.value()) : std::nullopt;
        return st.error();
    }
    end_session();   // one way of being signed in at a time
    std::lock_guard<std::mutex> lock(mu_);
    user_ = u.value();
    return u;
}

Result<NexusUser> NexusClient::sign_in_session(const NexusSession& s) {
    if (!o_.oauth.usable() || !o_.sessions || s.empty()) return make_error(ErrorCode::NexusNotAvailable, "nexus", "Signing in through the website is not available yet.", "Use your personal key for now.");
    auto u = user_from_access_token(s.access);
    if (!u.ok()) return u.error();
    if (auto st = o_.sessions->save(s.to_json()); !st.ok()) return st.error();
    end_session(&s);
    {
        std::lock_guard<std::mutex> lock(mu_);
        key_cache_ = std::string();
        user_ = u.value();
    }
    clear_cache();
    if (o_.keys) (void)o_.keys->clear();   // the personal key is not needed any more
    return u;
}

// The session ends here and at Nexus; `next` takes its place.
void NexusClient::end_session(const NexusSession* next) {
    const NexusSession old = session();
    {
        std::lock_guard<std::mutex> lock(mu_);
        session_ = next ? *next : NexusSession{};
    }
    if (old.empty()) return;
    if (!next && o_.sessions) (void)o_.sessions->clear();
    if (o_.http) oauth_revoke(*o_.http, o_.oauth, o_.app_version, old);
}

Status NexusClient::sign_out() {
    end_session();
    {
        std::lock_guard<std::mutex> lock(mu_);
        key_cache_ = std::string();
        user_.reset();
    }
    clear_cache();
    Status out = ok_status();
    if (o_.sessions) out = o_.sessions->clear();
    if (o_.keys)
        if (auto st = o_.keys->clear(); !st.ok()) out = st;
    return out;
}

Result<NexusSearchPage> NexusClient::search(const NexusSearchQuery& q) {
    Json body = Json::object_();
    const std::string text = trim_copy(q.text);
    if (text.size() >= 2 && text.size() <= 100) body.set("query", text);
    Json games = Json::array_();
    games.push(o_.game);
    Json filters = Json::object_();
    filters.set("games", std::move(games));
    filters.set("adult", "exclude");   // this program is not an adult-content browser
    body.set("filters", std::move(filters));
    const std::string sort = (q.sort == "new" || q.sort == "updated" || q.sort == "endorsements") ? q.sort : "downloads";
    Json s = Json::object_();
    s.set("field", sort);
    s.set("direction", "desc");
    body.set("sort", std::move(s));
    Json pg = Json::object_();
    pg.set("type", "page");
    pg.set("page", std::clamp(q.page, 1, 100));
    pg.set("page_size", std::clamp(q.page_size, 1, 100));
    body.set("pagination", std::move(pg));
    Call c;
    c.url = o_.v3_base + "/mods/search";
    c.method = "POST";
    c.body = body.dump();
    c.ttl = o_.ttl_search;
    auto r = call(c);
    if (!r.ok()) return r.error();
    if (r->status == 422) return make_error(ErrorCode::InvalidArgument, "nexus", "Nexus did not accept that search.", "Try other words (at least 2 letters).");
    if (r->status != 200) return make_error(ErrorCode::HttpStatus, "nexus", "Nexus answered with error " + std::to_string(r->status) + ".", "Try again later.");
    auto p = parse_nexus_search(r->body);
    if (!p.ok()) return p.error();
    p->from_cache = r->from_cache;
    p->stale = r->stale;
    return p;
}

Result<NexusModDetail> NexusClient::mod(int64_t mod_id) {
    if (mod_id <= 0) return make_error(ErrorCode::InvalidArgument, "nexus", "That is not a mod number.", "");
    Call c;
    c.url = o_.v3_base + "/games/" + o_.game + "/mods/" + std::to_string(mod_id);
    c.ttl = o_.ttl_mod;
    auto r = call(c);
    if (!r.ok()) return r.error();
    if (r->status == 404) return make_error(ErrorCode::NotFound, std::to_string(mod_id), "Nexus has no mod with that number for Demon's Souls.", "Check the link.");
    if (r->status == 403 || r->status == 451) return make_error(ErrorCode::HttpStatus, std::to_string(mod_id), "Nexus does not show this mod to this program (it may be hidden or for adults only).", "Open its page in the browser.");
    if (r->status != 200) return make_error(ErrorCode::HttpStatus, "nexus", "Nexus answered with error " + std::to_string(r->status) + ".", "Try again later.");
    auto d = parse_nexus_mod(r->body);
    if (!d.ok()) return d.error();
    d->from_cache = r->from_cache;
    return d;
}

Result<NexusFileList> NexusClient::files(int64_t mod_id) {
    if (mod_id <= 0) return make_error(ErrorCode::InvalidArgument, "nexus", "That is not a mod number.", "");
    Call c;
    c.url = o_.v1_base + "/games/" + o_.game + "/mods/" + std::to_string(mod_id) + "/files.json";
    c.send_key = c.need_key = true;
    c.ttl = o_.ttl_files;
    auto r = call(c);
    if (!r.ok()) return r.error();
    if (r->status == 404) return make_error(ErrorCode::NotFound, std::to_string(mod_id), "Nexus has no files for that mod.", "Check the link.");
    if (r->status != 200) return make_error(ErrorCode::HttpStatus, "nexus", "Nexus answered with error " + std::to_string(r->status) + ".", "Try again later.");
    auto f = parse_nexus_files(r->body);
    if (!f.ok()) return f.error();
    f->from_cache = r->from_cache;
    return f;
}

Result<ReleaseAsset> NexusClient::resolve(const NexusRequest& rq) {
    if (rq.mod_id <= 0 || rq.file_id <= 0) return make_error(ErrorCode::InvalidArgument, "nexus", "That is not a Nexus file.", "");
    const bool with_key = !rq.key.empty() && rq.expires > 0;
    if (with_key)
        for (unsigned char ch : rq.key)
            if (!(std::isalnum(ch) || ch == '-' || ch == '_')) return make_error(ErrorCode::InvalidArgument, "nexus", "The Nexus link's key is not valid.", "Click the download on the page again.");
    Call c;
    c.url = o_.v1_base + "/games/" + o_.game + "/mods/" + std::to_string(rq.mod_id) + "/files/" + std::to_string(rq.file_id) + "/download_link.json";
    if (with_key) c.url += "?key=" + url_encode(rq.key) + "&expires=" + std::to_string(rq.expires);
    c.send_key = c.need_key = c.essential = true;
    auto r = call(c);
    if (!r.ok()) return r.error();
    if (r->status == 403)
        return with_key ? make_error(ErrorCode::NexusLinkExpired, "nexus", "Nexus refused this download link.", "Click the download on the mod's page again.")
                        : make_error(ErrorCode::NexusNeedsWebsite, "nexus", "Nexus only gives this file to a free account from the mod's page.", "Open the page and click \"Mod Manager Download\".");
    if (r->status == 410 || r->status == 400)
        return make_error(ErrorCode::NexusLinkExpired, "nexus", "The Nexus download link has expired.", "Click the download on the mod's page again.");
    if (r->status == 404) return make_error(ErrorCode::NotFound, std::to_string(rq.file_id), "Nexus no longer has that file.", "The author may have removed it. Open the mod's page.");
    if (r->status != 200) return make_error(ErrorCode::HttpStatus, "nexus", "Nexus answered with error " + std::to_string(r->status) + ".", "Try again later.");
    auto j = Json::parse(r->body);
    if (!j.ok() || !j->is_array() || j->array.empty()) return bad_answer("download link");
    for (const Json& e : j->array) {
        const std::string uri = encode_uri(e.str("URI"));
        if (uri.empty() || !validate_url(uri, o_.url_policy).ok()) continue;
        ReleaseAsset a;
        a.url = uri;
        a.name = e.str("short_name");
        return a;
    }
    return bad_answer("download link");
}

Result<fs::path> NexusClient::thumbnail(const std::string& url) {
    if (o_.cache_dir.empty()) return make_error(ErrorCode::NotFound, "nexus", "No picture cache.", "");
    // only the servers a mod's page keeps its pictures on, also after a redirect
    auto check = [&](const std::string& u) -> Status {
        if (auto st = validate_url(u, o_.url_policy); !st.ok()) return st;
        const size_t hs = u.find("://") + 3, he = u.find_first_of("/?#:", hs);
        const std::string host = ascii_lower(u.substr(hs, he == std::string::npos ? std::string::npos : he - hs));
        if (!picture_host_allowed(host)) return make_error(ErrorCode::InsecureUrl, host, "That picture is not on a server this program loads pictures from.", "");
        return ok_status();
    };
    if (auto st = check(url); !st.ok()) return st.error();
    const std::string base = sha256_hex(url).substr(0, 40);
    std::error_code ec;
    for (const char* ext : {".webp", ".jpg", ".png"}) {
        const fs::path f = o_.cache_dir / "thumbs" / path_from_utf8(base + ext);
        if (fs::is_regular_file(f, ec)) {
            const auto age = std::chrono::system_clock::now() - std::chrono::clock_cast<std::chrono::system_clock>(fs::last_write_time(f, ec));
            if (!ec && age < std::chrono::seconds(o_.ttl_thumb)) return f;
        }
    }
    IHttpClient* http = o_.http;
    if (!http) return make_error(ErrorCode::NetworkError, "nexus", "This build has no way to reach the internet.", "");
    HttpRequest rq;
    rq.url = url;
    rq.timeout_ms = o_.timeout_ms;
    rq.no_redirect = true;   // each address is checked before anything is asked of it
    rq.headers = {{"User-Agent", "DemonsSoulsModManager/" + o_.app_version + " (Windows)"}};
    std::string body;
    int status = 0;
    for (int hop = 0; hop < 4; ++hop) {
        std::string next;
        body.clear();
        HttpCallbacks cb;
        cb.on_head = [&](const HttpHead& h) {
            status = h.status;
            if (h.status >= 300 && h.status < 400) next = h.header("location");
            return h.status == 200 && (!h.content_length || *h.content_length <= (4u << 20));
        };
        cb.on_data = [&](const void* d, size_t n) {
            body.append(static_cast<const char*>(d), n);
            return body.size() <= (4u << 20);
        };
        if (Status st = http->get(rq, cb); !st.ok()) return st.error();
        if (next.empty()) break;
        if (next[0] == '/' && next.compare(0, 2, "//") != 0) next = rq.url.substr(0, rq.url.find_first_of("/?#", rq.url.find("://") + 3)) + next;   // the same server
        if (auto st = check(next); !st.ok()) return st.error();
        rq.url = next;
    }
    if (status != 200 || body.empty() || body.size() > (4u << 20)) return make_error(ErrorCode::HttpStatus, "nexus", "The picture could not be loaded.", "");
    const unsigned char* b = reinterpret_cast<const unsigned char*>(body.data());
    const bool jpg = body.size() > 3 && b[0] == 0xFF && b[1] == 0xD8 && b[2] == 0xFF;
    const bool png = body.size() > 8 && b[0] == 0x89 && b[1] == 'P' && b[2] == 'N' && b[3] == 'G';
    const bool webp = body.size() > 12 && std::memcmp(b, "RIFF", 4) == 0 && std::memcmp(b + 8, "WEBP", 4) == 0;   // Nexus's servers send WebP
    if (!jpg && !png && !webp) return make_error(ErrorCode::Unsupported, "nexus", "The picture is in a format the window cannot show.", "");
    const fs::path out = o_.cache_dir / "thumbs" / path_from_utf8(base + (webp ? ".webp" : png ? ".png" : ".jpg"));
    fs::create_directories(out.parent_path(), ec);
    if (auto w = write_file_atomic(out, body); !w.ok()) return w.error();
    return out;
}

}  // namespace desmm
