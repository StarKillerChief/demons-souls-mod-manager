// SPDX-License-Identifier: MIT
// RML builders. Every visible text goes through the Localizer (assets/lang/*.json); nothing is hard coded except mod
// names, paths and versions, which are data.
#include "ui/views.hpp"
#include "ui/compat_ui.hpp"
#include "ui/views_detail.hpp"
#include "ui/views_catalog.hpp"
#include "ui/views_updates.hpp"
#include "ui/views_random.hpp"
#include "ui/views_requirements.hpp"
#include "desmm/locator.hpp"
#include "desmm/merge.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <ctime>
#include <set>

namespace desmm::ui {

// --- helpers --------------------------------------------------------------------------------------------------------

std::string html_escape(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 8);
    for (char c : s) {
        switch (c) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            case '{': o += "&#123;"; break;   // two of them open an expression in RmlUi, and the rest of the page would be lost
            case '}': o += "&#125;"; break;
            default: o += c;
        }
    }
    return o;
}

std::string human_size(uint64_t b) {
    char buf[32];
    if (b >= (1ull << 30)) std::snprintf(buf, sizeof buf, "%.1f GB", double(b) / double(1ull << 30));
    else if (b >= (1ull << 20)) std::snprintf(buf, sizeof buf, "%.0f MB", double(b) / double(1ull << 20));
    else if (b >= (1ull << 10)) std::snprintf(buf, sizeof buf, "%.0f KB", double(b) / double(1ull << 10));
    else std::snprintf(buf, sizeof buf, "%llu B", (unsigned long long)b);
    return buf;
}

uint32_t swatch_for(const std::string& name) {
    uint32_t h = 2166136261u;
    for (unsigned char c : name) h = (h ^ c) * 16777619u;
    // Muted dark tones in the palette's spirit: hue from the hash, low saturation and value.
    const float hue = float(h % 360u);
    const float s = 0.32f, v = 0.36f + float((h >> 9) % 14u) / 100.f;
    const float c = v * s, x = c * (1.f - std::abs(std::fmod(hue / 60.f, 2.f) - 1.f)), m = v - c;
    float r = 0, g = 0, b = 0;
    if (hue < 60) { r = c; g = x; }
    else if (hue < 120) { r = x; g = c; }
    else if (hue < 180) { g = c; b = x; }
    else if (hue < 240) { g = x; b = c; }
    else if (hue < 300) { r = x; b = c; }
    else { r = c; b = x; }
    auto q = [&](float f) { return uint32_t(std::lround((f + m) * 255.f)); };
    return (q(r) << 16) | (q(g) << 8) | q(b);
}

namespace detail {

std::string hex6(uint32_t c) {
    char b[16];
    std::snprintf(b, sizeof b, "#%06x", c & 0xffffff);
    return b;
}

// Upper case for the Latin letters PT-BR and English use (ASCII and the Latin-1 accents), UTF-8 in and out.
std::string upper_utf8(const std::string& s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = (unsigned char)s[i];
        if (c >= 'a' && c <= 'z') o += char(c - 32);
        else if (c == 0xC3 && i + 1 < s.size()) {
            const unsigned char d = (unsigned char)s[i + 1];
            o += '\xC3';
            o += (d >= 0xA0 && d <= 0xBE && d != 0xB7) ? char(d - 0x20) : char(d);
            ++i;
        } else o += char(c);
    }
    return o;
}

// Upper case for text that is already RML: tags and &entities are left alone (RmlUi's text-transform only knows ASCII).
std::string upper_html(const std::string& s) {
    std::string o, chunk;
    auto flush = [&] {
        o += upper_utf8(chunk);
        chunk.clear();
    };
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '<' || s[i] == '&') {
            flush();
            const char close = s[i] == '<' ? '>' : ';';
            const size_t e = s.find(close, i);
            if (e == std::string::npos) { o += s.substr(i); return o; }
            o += s.substr(i, e - i + 1);
            i = e;
        } else chunk += s[i];
    }
    flush();
    return o;
}

std::string html_escape_up(const std::string& s) { return html_escape(upper_utf8(s)); }

std::string mod_name(const std::string& name) { return "\x01" + name + "\x02"; }

std::string html_names(const std::string& text) {
    std::string h = html_escape(text);
    const auto swap = [&](const std::string& from, const std::string& to) {
        for (size_t at = 0; (at = h.find(from, at)) != std::string::npos; at += to.size()) h.replace(at, from.size(), to);
    };
    for (const char* open : {"&quot;\x01", "\xE2\x80\x9C\x01", "\x01"}) swap(open, "<b>");
    for (const char* close : {"\x02&quot;", "\x02\xE2\x80\x9D", "\x02"}) swap(close, "</b>");
    return h;
}

std::string html_names(const std::string& text, const std::vector<ModRow>& mods) {
    std::string s = text;
    for (const ModRow& m : mods) {
        const std::string quoted = "\"" + m.name + "\"", marked = "\"" + mod_name(m.name) + "\"";
        if (m.name.empty()) continue;
        for (size_t at = 0; (at = s.find(quoted, at)) != std::string::npos; at += marked.size()) s.replace(at, quoted.size(), marked);
    }
    return html_names(s);
}

std::string lowered(std::string s) {
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}

// A button / focusable. `nav` is the focus group.
std::string btn(const std::string& cls, const std::string& act, const std::string& nav, const std::string& inner, bool disabled) {
    std::string s = "<button class=\"btn " + cls + (disabled ? " disabled" : "") + "\"";
    if (!disabled) s += " data-act=\"" + html_escape(act) + "\" data-nav=\"" + nav + "\"";
    return s + ">" + inner + "</button>";
}

// The Item Randomizer's button (Library, and the empty Library): a title and one line that says what it does.
static std::string big_button(const char* kind, const std::string& act, const char* icon, const std::string& title, const std::string& sub) {
    return btn(std::string("rndbig ") + kind, act, "main", ico(icon) + "<span class=\"rt\"><b>" + html_escape(title) + "</b><span class=\"rs\">" + html_escape(sub) + "</span></span>");
}

static std::string rnd_button(const Localizer& loc) { return big_button("bgold", "rnd", "shuffle", "Item Randomizer", loc.tr("rnd.entry")); }

std::string compat_notices_html(const Localizer& loc, const std::string& lang, const CompatInfo& c, size_t limit, const std::string& ps5_button) {
    std::string h;
    size_t shown = 0;
    for (const CompatNote& n : c.notes) {
        if (shown >= limit) break;
        if (n.action == "info" && n.kind == "rpcs3_patch") continue;   // good news, not a warning
        const bool strong = n.action == "block" || n.action == "convert" || (n.action == "warn" && n.confidence != "low");
        std::string body = "<span class=\"small\">" + html_escape(compat_note_text(n, lang)) + "</span>";
        if (n.action == "convert") body += "<div class=\"small muted\">" + html_escape(loc.tr("compat.convert.auto")) + "</div>";
        if (n.kind == "ps5_remake" && !ps5_button.empty()) body += "<div class=\"nbtn\">" + ps5_button + "</div>";
        h += notice(strong ? "warn" : "info", strong ? "!" : "i", body);
        ++shown;
    }
    return h;
}

std::string variant_name(const Localizer& loc, const std::string& label) {
    return loc.has("variant." + label) ? loc.tr("variant." + label) : label;
}

std::string ico(const std::string& name) { return "<span class=\"ic ic-" + name + "\"></span>"; }

std::string notice(const std::string& kind, const std::string& bang, const std::string& body, const std::string& extra) {
    return "<div class=\"notice " + kind + "\"><span class=\"bang\">" + bang + "</span><div class=\"grow\">" + body + "</div>" + extra + "</div>";
}

std::string plural(const Localizer& loc, const std::string& key, size_t n, std::vector<std::string> args) {
    args.insert(args.begin(), std::to_string(n));
    return loc.tr(key + (n == 1 ? "_one" : "_many"), args);
}

std::string version_text(const std::string& v) {
    if (v.empty()) return "";
    return (std::isdigit((unsigned char)v[0]) ? "v" : "") + v;
}

std::string source_label(const Localizer& loc, const std::string& src) {
    if (src == "Randomizer") return loc.tr("rnd.made");
    if (src == "Arquivo") return loc.tr("src.file");
    if (src == "Pasta") return loc.tr("src.folder");
    if (src == "Incluído") return loc.tr("src.builtin");
    if (src == "Página") return loc.tr("src.page");
    return src;
}

const ModRow* find_mod(const AppState& s, const std::string& name) {
    for (const auto& m : s.lib.mods)
        if (m.name == name) return &m;
    return nullptr;
}

bool has_feature(const ModRow& m, const char* f) { return std::find(m.features.begin(), m.features.end(), f) != m.features.end(); }

std::string problem_text(const Localizer& loc, const ModRow& m) {
    // a package made for another tool: the analysis knows why, and says it in plain words (docs/compatibility.md)
    if (m.compat.blocks && !m.compat.notes.empty()) return compat_headline(m.compat, loc.language());
    const std::string key = "problem." + m.problem;
    if (m.problem == "program_failed" && loc.has(key)) return loc.tr(key, {m.program_problem});
    return loc.has(key) ? loc.tr(key) : m.reason;   // an unknown code shows the core's own text
}

std::string job_bar(const Localizer& loc, const Job& j) {
    const int p = job_percent(j);
    return "<div class=\"pbar\"><div class=\"bar\"><i style=\"width:" + std::to_string(p) + "%\"></i></div><span>" + std::to_string(p) + "%</span></div><div class=\"muted small\">" +
           html_escape(step_text(loc, j)) + "</div>";
}

const Job* job_for(const AppState& s, const std::string& mod, const char* kind = nullptr) {
    for (const auto& j : s.jobs)
        if (j.mod == mod && (!kind || j.kind == kind)) return &j;
    return nullptr;
}

}  // namespace detail

/// The first letter (UTF-8 aware) of a name, in capitals when it is an ASCII letter.
std::string initial_of(const std::string& n) {
    size_t i = 0;
    while (i < n.size() && (n[i] == ' ' || n[i] == '"' || n[i] == '(')) ++i;
    if (i >= n.size()) return "?";
    const unsigned char c = static_cast<unsigned char>(n[i]);
    const size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    std::string o = n.substr(i, len);
    if (len == 1 && o[0] >= 'a' && o[0] <= 'z') o[0] = char(o[0] - 32);
    return o;
}

std::string picture_style(const AppState& s, const std::string& catalog_id, uint32_t swatch) {
    std::string st = "background-color:" + detail::hex6(swatch);
    std::string name;
    if (!catalog_id.empty()) {
        auto it = s.thumb_index.find(catalog_id);
        if (it != s.thumb_index.end()) name = it->second;
    }
    if (!name.empty() && name.find_first_of("\"<>&' ") == std::string::npos) st += ";decorator:image(nxthumb-" + name + " cover center center)";
    return st;
}


namespace {
using namespace detail;

}  // namespace

int job_percent(const Job& j) { return int(std::clamp(j.percent, 0.0, 100.0) + 0.5); }

std::string when_text(const Localizer& loc, int64_t created, int64_t now) {
    std::time_t t = std::time_t(created), n = std::time_t(now);
    std::tm tm{}, nt{};
#ifdef _WIN32
    localtime_s(&tm, &t);
    localtime_s(&nt, &n);
#else
    localtime_r(&t, &tm);
    localtime_r(&n, &nt);
#endif
    char buf[48];
    if (tm.tm_year == nt.tm_year && tm.tm_yday == nt.tm_yday) {
        std::snprintf(buf, sizeof buf, "%02d:%02d", tm.tm_hour, tm.tm_min);
        return loc.tr("when.today", {buf});
    }
    std::snprintf(buf, sizeof buf, "%02d/%02d, %02d:%02d", tm.tm_mday, tm.tm_mon + 1, tm.tm_hour, tm.tm_min);
    return buf;
}

/// A mod's name as the player reads it: the one mod the manager makes itself has a name of its own in the player's language.
std::string display_name(const Localizer& loc, const std::string& name) {
    if (is_merged_mod_name(name)) return loc.tr("merged.short");
    if (name == "Tradução PT-BR") return loc.tr("name.ptbr");   // the built-in translation: a display name only; the folder, ids, codes and the installed state keep the key
    return name;
}

/// The label of a restore point in the player's language. The core writes English labels ("Before installing X"); they are recognised by
/// their start, whatever the point's reason is (the automatic texture merge used its own reason, which showed the English text).
std::string restore_label(const Localizer& loc, const RestoreRow& r) {
    struct Rule { const char* prefix; const char* key; };
    static const Rule rules[] = {{"Before installing ", "rp.auto.install"},   {"Before updating ", "rp.auto.update"},     {"Before removing ", "rp.auto.uninstall"},
                                 {"Before changing the version of ", "rp.auto.variant"}, {"Before reinstalling ", "rp.auto.reinstall"}, {"Before fixing ", "rp.auto.fix"},
                                 {"Before restoring ", "rp.auto.restore"}};
    for (const Rule& u : rules) {
        const std::string p = u.prefix;
        if (r.label.compare(0, p.size(), p) == 0 && r.label.size() > p.size()) return loc.tr(u.key, {display_name(loc, r.label.substr(p.size()))});
    }
    if (r.label.compare(0, 6, "Before") == 0 && r.label.find("looking for the mod") != std::string::npos) return loc.tr("rp.auto.bisect");
    if (r.label == "Restore point") return loc.tr("rp.manual.default");
    return r.label;
}

std::string error_text(const Localizer& loc, const ErrorInfo& e) {
    const char* key = nullptr;
    switch (e.code) {
        case 2: key = "err.disk"; break;
        case 5: key = "err.game_running"; break;
        case 7: key = "err.unsupported"; break;
        case 15: key = "err.no_file"; break;
        case 16: key = "err.newer_manager"; break;
        case 4: key = "err.exists"; break;
        case 3: key = "err.not_found"; break;
        case 8: key = "err.bad_name"; break;
        case 11: key = "err.state_corrupt"; break;
        case 12: key = "err.no_program"; break;
        case 21: key = "err.not_zip"; break;
        case 20: case 22: key = "err.archive_bad"; break;
        case 23: case 24: case 25: case 26: key = "err.archive_big"; break;
        case 27: case 28: case 29: case 32: key = "err.archive_unsafe"; break;
        case 30: key = "err.archive_encrypted"; break;
        case 33: key = "err.archive_multivolume"; break;
        case 34: key = "err.archive_memory"; break;
        case 31: key = "err.archive_compression"; break;
        case 40: case 41: key = "err.network"; break;
        case 42: {   // the core's message carries the HTTP status: "... (error 403)." or "... with error 429."
            const size_t at = e.message.rfind("error ");
            const int status = at == std::string::npos ? 0 : std::atoi(e.message.c_str() + at + 6);
            const char* k = status == 403 || status == 401 ? "err.http_denied"
                            : status == 404 || status == 410 ? "err.http_gone"
                            : status == 429 ? "err.http_busy"
                            : status >= 500 ? "err.http_down" : "err.http";
            if (loc.has(k)) return loc.tr(k, {status > 0 ? std::to_string(status) : std::string("?")});
            key = "err.network";
            break;
        }
        case 43: case 44: key = "err.hash"; break;
        case 45: key = "err.size"; break;
        case 53: key = "err.nx_answer"; break;
        case 46: case 47: key = "err.release"; break;
        case 48: key = "err.nexus"; break;
        case 49: key = "err.nx_signin"; break;
        case 50: key = "err.nx_site"; break;
        case 52: key = "err.nx_expired"; break;
        case 80: {   // a package Soulbrandt cannot load: the analysis's own sentence when there is one
            const bool pt = loc.language().compare(0, 2, "pt") == 0;
            if (pt && !e.detail_pt.empty()) return loc.tr("err.incompatible", {e.detail_pt});
            return loc.tr("err.incompatible", {e.message});
        }
        case 83: case 84: return loc.language().compare(0, 2, "pt") == 0 && !e.detail_pt.empty() ? e.detail_pt : e.message;   // which file, and what was found
        case 81: key = "err.convert_mismatch"; break;
        case 82: key = "err.convert_damaged"; break;
        case 70: key = "err.generated"; break;
        case 71: key = "err.game_files"; break;
        case 60: key = "err.rp_missing"; break;
        case 61: key = "err.rp_source"; break;
        default: break;
    }
    if (e.code == 1 && e.subject == "collection") key = "err.collection";
    if (e.code == 1 && e.subject == "nxm") key = "err.nxm_link";
    if (e.code == 1 && e.message.rfind("That Nexus link is for another game", 0) == 0) key = "err.nxm_game";
    if (e.code == 51) {   // Nexus asked for a pause: the core put the seconds in `subject`
        const long secs = std::max(1L, std::atol(e.subject.c_str()));
        const std::string when = secs >= 90 ? loc.tr("time.minutes", {std::to_string((secs + 59) / 60)}) : loc.tr("time.seconds", {std::to_string(secs)});
        return loc.tr("err.nx_rate", {when});
    }
    if (key && loc.has(key)) return loc.tr(key, {e.subject});
    // No translation for this one: show the core's plain English message and its hint rather than a bare code.
    std::string s = e.message;
    if (!e.hint.empty()) s += " " + e.hint;
    return s;
}

std::string step_text(const Localizer& loc, const Job& j) {
    const std::string k = "step." + (j.step.empty() ? std::string("resolve") : j.step);
    return loc.has(k) ? loc.tr(k) : loc.tr("step.working");
}

// --- chrome ---------------------------------------------------------------------------------------------------------

std::string view_titlebar_title(const Localizer& loc) { return "<span class=\"tico\"></span>" + html_escape(loc.tr("app.title")); }

std::string brand_logo(const AppState& s, const char* extra) { return std::string("<div class=\"brandlogo") + (s.art_present ? "" : " own") + extra + "\"></div>"; }

// The automatic points that read the same and were made in the same minute (older versions made several for one action) are shown as one row
// with a count; the row stands for all of them.
RestoreGroup restore_group(const Localizer& loc, const std::vector<RestoreRow>& all, size_t at, int64_t now) {
    // the points the automatic texture merge made (an older version made one per step, several in one minute) read as one row
    auto about_merge = [](const RestoreRow& x) { return x.automatic && (x.label.find(kMergedModName) != std::string::npos || x.label.find("Merged textures (made by the manager)") != std::string::npos); };
    auto alike = [&](const RestoreRow& a, const RestoreRow& b) {
        if (!a.automatic || !b.automatic || about_merge(a) != about_merge(b)) return false;
        return when_text(loc, a.created_unix, now) == when_text(loc, b.created_unix, now) && (about_merge(a) || restore_label(loc, a) == restore_label(loc, b));
    };
    RestoreGroup g{at, at, at < all.size() && about_merge(all[at])};
    if (at >= all.size()) return g;
    while (g.first > 0 && alike(all[g.first - 1], all[at])) --g.first;
    while (g.last + 1 < all.size() && alike(all[at], all[g.last + 1])) ++g.last;
    return g;
}

namespace {

// --- device-aware button glyphs: the game's own (PlayStation look, cut from the player's menu textures), plain keycaps, Xbox letters ---

std::string kc(const std::string& label) { return "<span class=\"kc\">" + html_escape(label) + "</span>"; }
std::string kc_icon(const char* ic) { return std::string("<span class=\"kc\"><span class=\"ic ic-") + ic + "\"></span></span>"; }

enum class Pr { Move, Accept, Back, TabPrev, TabNext, PagePrev, PageNext, Context, Toggle, Select, Start, Filters, Scroll, Fog };

std::string glyph(const AppState& s, Pr p) {
    const std::string& st = s.prompt;
    if (st == "ps") {
        switch (p) {
            case Pr::Move: return "<span class=\"pg g-ud\"></span>";   // ours: the directional pad with up and down lit; not two triangles, which are the order buttons in the Library
            case Pr::Accept: return "<span class=\"pg g-cross\"></span>";
            case Pr::Back: return "<span class=\"pg g-circ\"></span>";
            case Pr::TabPrev: return "<span class=\"ksh\">L1</span>";   // drawn with the font: the game's 30-pixel picture is blocky on a PC screen
            case Pr::TabNext: return "<span class=\"ksh\">R1</span>";
            case Pr::Context: return "<span class=\"pg g-tri\"></span>";   // the game's own triangle (Y on an Xbox pad)
            case Pr::Toggle: return "<span class=\"pg g-sq\"></span>";
            case Pr::PagePrev: return "<span class=\"ksh\">L2</span>";
            case Pr::PageNext: return "<span class=\"ksh\">R2</span>";
            case Pr::Select: return "<span class=\"ksel\">Select</span>";   // the console's small SELECT plate, drawn in the game's colours
            case Pr::Start: return std::string("<span class=\"ksel\">") + (s.pad_options ? "Options" : "Start") + "</span>";
            case Pr::Filters: return "<span class=\"stk press\">L3</span>";   // round, like the stick it is
            case Pr::Fog: return "<span class=\"stk press\">R3</span>";
            case Pr::Scroll: return "<span class=\"stk\">R</span>";
        }
    }
    if (st == "xbox") {
        switch (p) {
            case Pr::Move: return "<span class=\"pg g-ud\"></span>";
            case Pr::Accept: return "<span class=\"xb xa\">A</span>";
            case Pr::Back: return "<span class=\"xb xbb\">B</span>";
            case Pr::TabPrev: return kc("LB");
            case Pr::TabNext: return kc("RB");
            case Pr::Toggle: return "<span class=\"xb xx\">X</span>";
            case Pr::PagePrev: return kc("LT");
            case Pr::PageNext: return kc("RT");
            case Pr::Context: return "<span class=\"xb xy\">Y</span>";
            case Pr::Select: return kc("View");
            case Pr::Start: return kc("Menu");
            case Pr::Filters: return "<span class=\"stk press\">LS</span>";
            case Pr::Fog: return "<span class=\"stk press\">RS</span>";
            case Pr::Scroll: return "<span class=\"stk\">R</span>";
        }
    }
    switch (p) {
        case Pr::Move: return kc_icon("tup") + kc_icon("tdown");
        case Pr::Accept: return kc("Enter");
        case Pr::Back: return kc("Esc");
        case Pr::TabPrev: return kc("PgUp");
        case Pr::TabNext: return kc("PgDn");
        case Pr::Toggle: return kc("F");
        case Pr::PagePrev: return kc("Home");
        case Pr::PageNext: return kc("End");
        case Pr::Context: return kc("R");
        case Pr::Select: return kc("Ctrl+O");
        case Pr::Start: return kc("Enter");
        case Pr::Filters: return kc("F");
        case Pr::Scroll: return {};
    }
    return {};
}

std::string prompt_item(const std::string& glyphs, const std::string& verb, const char* cls = "") { return std::string("<span class=\"pr ") + cls + "\">" + glyphs + "<span class=\"pv\">" + html_escape(verb) + "</span></span>"; }

const char* plate_key(Screen sc) {
    switch (sc) {
        case Screen::Setup: return "plate.setup";
        case Screen::Library: return "plate.lib";
        case Screen::Explore: return "plate.explore";
        case Screen::Collections: return "plate.coll";
        case Screen::Restore: return "plate.restore";
    }
    return "plate.lib";
}

}  // namespace

size_t player_mods(const AppState& s) {
    size_t n = 0;
    for (const auto& m : s.lib.mods) n += m.made_by_manager ? 0 : 1;
    return n;
}

std::string filters_glyph(const AppState& s) { return glyph(s, Pr::Filters); }
std::string page_tab_glyph(const AppState& s, bool next) { return glyph(s, next ? Pr::PageNext : Pr::PagePrev); }

std::string view_brand(const AppState& s, const Localizer& loc) {
    if (s.modal.kind != ModalKind::None && s.screen == Screen::Setup) return "<div class=\"plate\">" + html_escape(loc.tr("plate.setup")) + "</div>";
    return "<div class=\"plate\">" + html_escape(loc.tr(plate_key(s.screen))) + "</div>";
}

std::string view_gamepill(const AppState& s, const Localizer& loc) {
    std::string h;
    const std::string ver = s.program_version.empty() ? "" : " " + html_escape(s.program_version);
    const bool setup = s.screen == Screen::Setup;
    // both versions, always; a newer one turns the name into the button that updates it
    if (!setup || s.setup.program_found) {
        const std::string dot = std::string("<span class=\"dot") + (s.lib.game_running ? " warn" : "") + "\"></span>";
        const std::string open = s.lib.game_running ? " · <b class=\"warnc\">" + html_escape(loc.tr("pill.running")) + "</b>" : std::string();
        h += "<span class=\"pill\">" + dot + (!setup && game_update_available(s) ? game_update_button(s, loc) : "Soulbrandt" + ver) + open + "</span>";
    }
    if (!setup && manager_update_available(s)) h += "<span class=\"pill\">" + manager_update_button(s, loc) + "</span>";
    else if (!s.upd.current.empty()) h += "<span class=\"pill\">DS Mod Manager " + html_escape(s.upd.current) + "</span>";
    if (s.screen != Screen::Setup) h += "<span class=\"profile\">" + html_escape(loc.tr("profile")) + " <span class=\"profname\">" + html_escape(loc.tr("profile.default")) + "</span></span>";
    return h;
}

bool can_play(const AppState& s) { return !s.lib.game_running && s.setup.program_found && s.setup.mods_supported; }

std::string view_play(const AppState& s, const Localizer& loc) {
    if (s.screen == Screen::Setup && !s.setup.program_found) return "";
    const bool can = can_play(s);
    const bool pad = (s.prompt == "ps" || s.prompt == "xbox") && s.screen != Screen::Setup;   // held, its button opens Play; a tap is the quick menu
    const bool pulse = s.first_done && can;
    std::string cls = std::string("play") + (can ? "" : " disabled") + (pulse ? " pulse" : "") + (s.lib.game_running ? " running" : "");
    return std::string(can ? "<div class=\"pglow\"></div>" : "") + "<button class=\"" + cls + "\"" + (can ? " data-act=\"play\" data-nav=\"top\" data-hint=\"" + html_escape(loc.tr("hint.play")) + "\"" : "") + "><span id=\"playfill\"></span><span class=\"pl1\">" + html_escape(loc.tr("play")) + "</span>" + (can && pad ? "<span class=\"pl2\">" + html_escape(loc.tr("play.hold")) + " " + glyph(s, Pr::Start) + "</span>" : s.lib.game_running ? "<span class=\"pl2\">" + html_escape(loc.tr("play.running")) + "</span>" : std::string()) + "</button>";
}

/// A long account name keeps the header on one line: the first characters and an ellipsis (the full name is in the sign-in box).
static std::string short_name(const std::string& n, size_t max_chars) {
    size_t chars = 0, i = 0;
    while (i < n.size()) {
        const unsigned char c = static_cast<unsigned char>(n[i]);
        const size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        if (chars == max_chars) return n.substr(0, i) + "\xE2\x80\xA6";
        i += len;
        ++chars;
    }
    return n;
}

/// A dashed frame made of four strips of our own tiny dash pictures (RmlUi has no dashed border): the pattern keeps its
/// proportions at every window scale. Put it first inside an element with class "dashed".
static const char* const kDashFrame = "<i class=\"dz dt\"></i><i class=\"dz db\"></i><i class=\"dz dl\"></i><i class=\"dz dr\"></i>";

std::string view_nav(const AppState& s, const Localizer& loc) {
    if (s.screen == Screen::Setup) return "";
    size_t upd = 0;
    for (const auto& m : s.lib.mods)
        if (!m.update.empty()) ++upd;
    struct T { Screen sc; const char* go; const char* key; size_t badge; };
    const T tabs[] = {{Screen::Library, "lib", "tab.lib", upd}, {Screen::Explore, "explore", "tab.explore", 0}, {Screen::Collections, "coll", "tab.coll", 0}, {Screen::Restore, "restore", "tab.restore", 0}};
    std::string h = "<div class=\"nav\"><span class=\"navg\">" + glyph(s, Pr::TabPrev) + "</span>";
    for (const auto& t : tabs) {
        h += std::string("<div class=\"tab") + (s.screen == t.sc ? " cur" : "") + "\" data-act=\"go|" + t.go + "\" data-nav=\"tabs\" data-hint=\"" + html_escape(loc.tr(std::string("hint.go.") + t.go)) + "\">" + html_escape(loc.tr(t.key));
        if (t.badge) h += "<span class=\"badge\">" + std::to_string(t.badge) + "</span>";
        h += "</div>";
    }
    h += "<span class=\"navg\">" + glyph(s, Pr::TabNext) + "</span><span class=\"sp\"></span>";
    const bool pad = (s.prompt == "ps" || s.prompt == "xbox") && !manager_update_available(s);   // Select / View is on the button it presses (an update takes it)
    h += "<div class=\"nxchip pcchip dashed\" data-act=\"pcpick\" data-nav=\"tabs\" data-hint=\"" + html_escape(loc.tr("hint.pcpick")) + "\">" + kDashFrame + (pad ? glyph(s, Pr::Select) + "<span class=\"ic ic-plus tight\"></span>" : ico("plus")) + "<span class=\"lbl\">" + html_escape(loc.tr("pc.btn")) + "</span></div>";
    const NexusAccount& a = s.nexus;
    const std::string label = a.signed_in ? (a.user_known ? loc.tr("nxa.chip.in", {short_name(a.name, 12)}) : loc.tr("nxa.chip.saved")) : loc.tr("nxa.chip.out");
    h += std::string("<div class=\"nxchip") + (a.signed_in ? " on" : "") + "\" data-act=\"nxlogin\" data-nav=\"tabs\" data-hint=\"" + html_escape(loc.tr("hint.nxlogin")) + "\"><span class=\"nxl\">" + html_escape(label) + "</span><span class=\"nxs\">Nexus</span></div>";
    h += "</div>";
    return h;
}

std::string osk_fn_glyph(const AppState& s, OskFn f) {
    if (s.prompt == "kbm") return f == OskFn::Back ? kc("Esc") : f == OskFn::Go ? kc("Enter") : std::string();
    switch (f) {
        case OskFn::Shift: return glyph(s, Pr::PagePrev);
        case OskFn::Alt: return glyph(s, Pr::PageNext);
        case OskFn::Space: return glyph(s, Pr::Context);
        case OskFn::Erase: return glyph(s, Pr::Toggle);
        case OskFn::Back: return glyph(s, Pr::Back);
        case OskFn::Go: return glyph(s, Pr::Start);
    }
    return {};
}

std::string accept_name(const AppState& s, const Localizer&) { return s.prompt == "ps" ? "X" : s.prompt == "xbox" ? "A" : "Enter"; }

std::string view_prompts(const AppState& s, const Localizer& loc) {
    std::string h;
    if (s.osk.open) {
        if (s.prompt == "kbm") return prompt_item(kc("Enter"), s.osk.go) + prompt_item(kc("Esc"), loc.tr("osk.back"));
        return prompt_item(glyph(s, Pr::Move), loc.tr("prompt.choose")) + prompt_item(glyph(s, Pr::Accept), loc.tr("osk.type")) + prompt_item(glyph(s, Pr::TabPrev) + glyph(s, Pr::TabNext), loc.tr("osk.caret"));
    }
    if (s.viewer.open || (s.photo_focus && s.modal.kind == ModalKind::None)) {
        std::string id = s.viewer.id;
        if (!s.viewer.open) id = shown_media(s);
        const MediaSet* g = media_of(s, id);
        const bool video = g && g->items[size_t(std::clamp(g->at, 0, int(g->items.size()) - 1))].video;
        if (g && g->items.size() > 1) h += prompt_item(s.prompt == "ps" ? glyph(s, Pr::Move) : kc_icon("tleft") + kc_icon("tright"), loc.tr(s.viewer.open ? "gal.p.step" : "gal.p.photo"));
        if (!s.viewer.open) h += prompt_item(glyph(s, Pr::Accept), loc.tr("gal.p.zoom"));
        else if (video) h += prompt_item(glyph(s, Pr::Accept), loc.tr(s.viewer.failed ? "gal.video.open" : s.viewer.playing ? "gal.p.pause" : "gal.p.play"));
        if (!(s.viewer.open && video && s.viewer.failed)) h += prompt_item(glyph(s, Pr::Context), loc.tr("prompt.openpage"));   // the same action, already named
        return h + (s.viewer.open || s.screen == Screen::Explore ? prompt_item(glyph(s, Pr::Back), loc.tr(s.viewer.playing ? "gal.p.stop" : s.viewer.open ? "prompt.close" : "prompt.back")) : std::string());
    }
    if (s.modal.kind != ModalKind::None) {
        h += prompt_item(glyph(s, Pr::Move), loc.tr("prompt.move")) + prompt_item(glyph(s, Pr::Accept), loc.tr("prompt.confirm"));
        if (s.modal.kind == ModalKind::PcPick) {   // "Look in another folder" has its own button, so it is reachable without scrolling the whole list
            const bool pad = s.prompt == "ps" || s.prompt == "xbox";
            h += prompt_item(pad ? glyph(s, Pr::Toggle) : kc("Ctrl+O"), loc.tr("prompt.otherfolder"));
        }
        h += prompt_item(glyph(s, Pr::Back), loc.tr("prompt.close"));
    } else if (s.screen == Screen::Setup) {
        h += prompt_item(glyph(s, Pr::Move), loc.tr("prompt.move")) + prompt_item(glyph(s, Pr::Accept), loc.tr("prompt.choose"));
        if (s.setup.program_found && s.setup.mods_supported) h += prompt_item(glyph(s, Pr::Start), loc.tr("prompt.continue"));
    } else {
        // what each button really does here: A selects a library row (X / Square turns it on or off); Y / Triangle opens the mod on Nexus on both; on Explore A opens the card's panel
        h += prompt_item(glyph(s, Pr::Move), loc.tr("prompt.move"), "mv") + prompt_item(glyph(s, Pr::Accept), loc.tr(s.screen == Screen::Library ? "prompt.details" : "prompt.select"));
        if (s.screen == Screen::Library) h += prompt_item(glyph(s, Pr::Toggle), loc.tr("prompt.toggle"));
        if (s.screen == Screen::Library || s.screen == Screen::Explore) h += prompt_item(glyph(s, Pr::Context), loc.tr("prompt.openpage"));
        if (s.screen == Screen::Library && player_mods(s) > 1 && !s.lib.profile.usable) h += prompt_item(glyph(s, Pr::PagePrev) + glyph(s, Pr::PageNext), loc.tr("prompt.order"), "low");   // goes first when space is short: the row itself shows the keys
        if (s.screen != Screen::Library) h += prompt_item(glyph(s, Pr::Back), loc.tr("prompt.back"));
    }
    return h;
}

std::string view_foot(const AppState& s, const Localizer& loc) {
    std::string h = std::string("<div id=\"prompts\" class=\"prompts") + (s.art_busy ? " artbusy" : "") + "\">" + view_prompts(s, loc) + "</div>";
    if (s.art_busy)
        h += "<span class=\"artline\">" + html_escape(loc.tr("art.making")) + "</span><div class=\"artbar\"><i style=\"width:" + std::to_string(std::clamp(s.art_pct, 0, 100)) + "%\"></i></div><span class=\"muted\">" +
             std::to_string(std::clamp(s.art_pct, 0, 100)) + "%</span>";
    h += "<span class=\"sp\"></span>";
    // the fog switch where it can be found (it used to live only in About): on / paused by the player / held still by Windows' own "no animations"
    // with a controller the bar is always the same three things: the fog's own button (press the right stick), the quick menu (folder, about, ...) and the
    // report button; with keyboard and mouse everything is a link
    const bool pad = s.prompt == "ps" || s.prompt == "xbox";
    if (s.reduce_motion) h += "<span class=\"link fogsw locked\" data-hint=\"" + html_escape(loc.tr("fog.os")) + "\">" + html_escape(loc.tr("fog.foot.os")) + "</span>";
    else h += "<span class=\"link fogsw\" data-act=\"fogtog\" data-nav=\"foot\" data-hint=\"" + html_escape(loc.tr("fog.hint")) + "\">" +
              (pad && s.screen != Screen::Setup && s.modal.kind == ModalKind::None ? "<span id=\"fogfill\"></span><span class=\"fhold\">" + html_escape(loc.tr("play.hold")) + "</span>" + glyph(s, Pr::Fog) : std::string()) + html_escape(loc.tr(s.fog_paused ? "fog.foot.off" : "fog.foot.on")) + "</span>";
    if (s.screen != Screen::Setup) {
        if (pad && s.modal.kind == ModalKind::None) h += "<span class=\"fmore\">" + glyph(s, Pr::Start) + html_escape(loc.tr("quick.title")) + "</span>";
        h += btn("small report", "help", "foot", ico("flag") + html_escape(loc.tr("help.title")));   // the highlighted way to ask for help
        if (!pad) h += "<span class=\"link lkopen\" data-act=\"openmods\" data-nav=\"foot\">" + html_escape(loc.tr("foot.openmods")) + "</span>";
    }
    if (!pad || s.screen == Screen::Setup) h += "<span class=\"link\" data-act=\"about\" data-nav=\"foot\">" + html_escape(loc.tr("about")) + "</span>";
    // the last thing on the right, with every device (a controller also has it in the quick menu, L1)
    if (s.screen != Screen::Setup) h += "<span class=\"link lklang\" data-act=\"langs\" data-nav=\"foot\" data-hint=\"" + html_escape(loc.tr("lang.hint")) + "\">" + ico("lang") + "<span class=\"lt\">" + html_escape(loc.tr("lang.title")) + "</span></span>";
    return h;
}

std::string view_tray(const AppState& s, const Localizer& loc) {
    if (s.jobs.empty()) return "";
    auto all_kind = [&](const char* k) {
        return std::all_of(s.jobs.begin(), s.jobs.end(), [&](const Job& j) { return j.kind == k || (std::string(k) == "install" && (j.kind == "catalog" || j.kind == "collection")); });
    };
    std::string title = loc.tr("tray.working");
    if (all_kind("switch")) title = loc.tr("tray.switch");
    else if (all_kind("reinstall")) title = loc.tr("tray.reinstall");
    else if (all_kind("update")) title = loc.tr("tray.update");
    else if (all_kind("install")) title = loc.tr("tray.install");
    else if (all_kind("uninstall")) title = loc.tr("tray.uninstall");
    else if (all_kind("restore")) title = loc.tr("tray.restore");
    std::string h = "<span class=\"tt\">" + html_escape(title) + "</span>";
    if (s.jobs.size() > 1) {
        int sum = 0;
        for (const auto& j : s.jobs) sum += job_percent(j);
        h += "<span class=\"muted\">" + html_escape(loc.tr("tray.queue", {std::to_string(s.jobs.size()), std::to_string(sum / int(s.jobs.size()))})) + "</span>";
    }
    for (const auto& j : s.jobs) {
        const std::string show = j.key == "nexus-window" ? " data-act=\"queueshow\" data-nav=\"tray\"" : "";
        h += "<div class=\"job\"><span class=\"jn\"" + show + ">" + html_escape(j.mod) + "</span><div class=\"bar\"><i style=\"width:" + std::to_string(job_percent(j)) + "%\"></i></div><span class=\"jp\">" +
             std::to_string(job_percent(j)) + "% · " + html_escape(step_text(loc, j)) + "</span>";
        if (j.kind == "install" || j.kind == "catalog" || j.kind == "collection" || j.kind == "update" || j.kind == "switch" || j.kind == "reinstall" || j.kind == "restore" || j.kind == "uninstall" || j.kind == "fix")
            h += "<span class=\"jb\" data-act=\"cancel|" + std::to_string(j.id) + "\" data-nav=\"tray\" title=\"" + html_escape(loc.tr("cancel")) + "\">×</span>";
        h += "</div>";
    }
    return h;
}

std::string view_toast(const AppState& s, const Localizer& loc) {
    (void)loc;
    if (s.toast.empty()) return "";
    return std::string("<div class=\"toastc") + (s.jobs.empty() ? "" : " lift") + (s.toast_bad ? " bad" : "") + "\">" + (s.toast_check ? detail::ico("check") : std::string()) + "<span class=\"tmsg\">" + html_escape(s.toast) + "</span><span class=\"jb\" data-act=\"toastx\" title=\"×\">×</span></div>";
}

std::string view_drop(const AppState& s, const Localizer& loc) {
    if (!s.dragging) return "";
    // the dashed frame is the one the header button has, thicker and in the focus colour (CSS: #drop .dz)
    // the order the owner asked for: title, what is accepted (bold), the promise, a larger gap
    return std::string(kDashFrame) + "<div class=\"dropbig\">" + html_escape(loc.tr("drop.title")) + "</div><div class=\"dropsmall\"><b>" + html_escape(loc.tr("pc.accepts")) + "</b></div><div class=\"dropsmall dropnote\">" + html_escape(loc.tr("drop.review")) + "</div>";
}

// --- setup ----------------------------------------------------------------------------------------------------------

namespace {

std::string stepper(const AppState& s, const Localizer& loc, int cur) {
    (void)s;
    std::string h = "<div class=\"stepper\">";
    h += cur == 1 ? "<span class=\"cur\">" + html_escape(loc.tr("step1")) + "</span>" : "<span class=\"d\">" + html_escape(loc.tr("step1")) + " " + ico("check") + "</span>";
    h += cur == 2 ? "<span class=\"cur\">" + html_escape(loc.tr("step2")) + "</span>" : "<span>" + html_escape(loc.tr("step2")) + "</span>";
    return h + "</div>";
}

// Each language by its own name, so it is found from any other.
constexpr std::pair<const char*, const char*> kLanguages[] = {{"pt-BR", "Português (Brasil)"}, {"en", "English"}};

std::string lang_switch(const AppState& s, const Localizer& loc) {
    (void)loc;
    std::string h = "<span class=\"seg\">";
    h += std::string("<span class=\"segb") + (s.lang == "pt-BR" ? " cur" : "") + "\" data-act=\"lang|pt-BR\" data-nav=\"setup\" data-chain=\"setup\">Português (Brasil)</span>";
    h += std::string("<span class=\"segb") + (s.lang == "en" ? " cur" : "") + "\" data-act=\"lang|en\" data-nav=\"setup\" data-chain=\"setup\">English</span>";
    return h + "</span>";
}

std::string setup_html(const AppState& s, const Localizer& loc) {
    const SetupInfo& si = s.setup;
    std::string h = "<div class=\"setup\"><div class=\"box\"><div class=\"sbody\" id=\"setupscroll\">" + stepper(s, loc, 1);
    // as on the first page of the next step: the logo on the left, the words on its right, what to do below
    auto head = [&](const std::string& title, const std::string& body) {
        return "<div class=\"ehead\">" + brand_logo(s, "") + "<div class=\"etxt\"><h2>" + title + "</h2><div class=\"eline\"></div><p class=\"lead\">" + body + "</p></div></div>";
    };
    auto other_folder = [&] {
        return "<div class=\"opt other\" data-act=\"setup_pick\" data-nav=\"setup\" data-chain=\"setup\">" + ico("folder") + "<div><b>" + html_escape(loc.tr("setup.other.title")) + "</b><div>" +
               html_escape(loc.tr("setup.other.sub")) + "</div></div></div>";
    };
    std::string bar = "<div class=\"sbar\"><span class=\"sblang\">" + html_escape(loc.tr("setup.language")) + "</span>" + lang_switch(s, loc) + "<span class=\"sp\"></span>";
    if (!si.program_found) {
        h += head(html_escape(loc.tr("setup.notfound.title")), html_escape(loc.tr("setup.notfound.body")));
        h += other_folder();
        h += "<div class=\"sbtns\">" + btn("sec", "setup_retry", "setup\" data-chain=\"setup", ico("refresh") + html_escape(loc.tr("setup.retry"))) + "</div>";
        h += "<p class=\"small muted\">" + html_escape(loc.tr("setup.notfound.hint")) + "</p></div>";
        return h + bar + "</div></div></div>";
    }
    std::vector<SetupCopy> copies = si.copies;
    if (copies.empty()) copies.push_back({si.program_dir, si.version, si.mods_supported, si.portable});
    int newest = -1;   // the newest supported copy gets the "recommended" badge when there is more than one
    for (size_t i = 0; i < copies.size(); ++i)
        if (copies[i].supported && (newest < 0 || desmm::compare_version_core(copies[i].version, copies[size_t(newest)].version) > 0)) newest = int(i);
    const std::string ver = si.version.empty() ? "?" : si.version;
    h += head(html_escape(loc.tr("setup.title")), loc.tr(copies.size() > 1 ? "setup.body.n" : "setup.body.1", {std::to_string(copies.size())}));
    for (size_t i = 0; i < copies.size(); ++i) {
        const SetupCopy& c = copies[i];
        const bool cur = c.dir == si.program_dir;
        std::string badge;
        if (copies.size() > 1) {
            if (!c.supported) badge = " <span class=\"tag off\">" + html_escape(loc.tr("setup.badge.nomods")) + "</span>";
            else if (int(i) == newest) badge = " <span class=\"tag on\">" + html_escape(loc.tr("setup.badge.newest")) + "</span>";
            else badge = " <span class=\"tag off\">" + html_escape(loc.tr("setup.badge.old")) + "</span>";
        }
        std::string sub = html_escape(c.dir) + (c.portable ? " · " + html_escape(loc.tr("setup.portable")) : "");
        if (copies.size() > 1 && c.supported && int(i) != newest) sub += " · " + html_escape(loc.tr("setup.old.line"));
        h += std::string("<div class=\"opt") + (cur ? " cur" : "") + "\" data-act=\"setup_copy|" + std::to_string(i) + "\" data-nav=\"setup\" data-chain=\"setup\"><span class=\"rad\"></span><div><b>Soulbrandt " +
             html_escape(c.version.empty() ? loc.tr("setup.unknown") : c.version) + "</b>" + badge + "<div>" + sub + "</div></div></div>";
    }
    h += other_folder();
    h += "<div class=\"modsin muted small\">" + html_escape(loc.tr("setup.modsin", {si.mods_dir})) + "</div>";
    if (!si.mods_supported) h += notice("err", "!", si.version.empty() ? loc.tr("setup.old.unknown") : loc.tr("setup.old", {ver}));
    if (si.ptbr_standalone) h += notice("info", "i", loc.tr("setup.ptbr"));
    h += "</div>";
    bar += btn("sec", "setup_retry", "setup\" data-chain=\"setup", ico("refresh") + html_escape(loc.tr("setup.retry")));
    if (si.mods_supported) bar += btn("primary", "setup_continue", "setup\" data-chain=\"setup", html_escape(loc.tr("setup.continue.with", {ver})));
    else bar += "<span class=\"muted small cantcont\">" + html_escape(loc.tr("setup.cant")) + "</span>";
    return h + bar + "</div></div></div>";
}

}  // namespace

// --- library: empty -------------------------------------------------------------------------------------------------

namespace {

std::string empty_html(const AppState& s, const Localizer& loc) {
    std::string h = "<div class=\"empty\"><div class=\"ebox\">";
    if (s.show_stepper) h += stepper(s, loc, 2);
    // the logo on the left, as tall as the words on its right: title, what mods are, a line, the three steps
    h += "<div class=\"ehead\">" + brand_logo(s, "") + "<div class=\"etxt\"><h2>" + html_escape(loc.tr("empty.title")) + "</h2><p class=\"lead\">" + loc.tr("empty.body") + "</p><div class=\"eline\"></div>";
    h += "<div class=\"how\"><div><b>1</b><span>" + html_escape(loc.tr("empty.how1")) + "</span></div><i class=\"harrow\"></i><div><b>2</b><span>" + html_escape(loc.tr("empty.how2")) +
         "</span></div><i class=\"harrow\"></i><div><b>3</b><span>" + loc.tr("empty.how3") + "</span></div></div></div></div>";
    h += "<div class=\"ecards\">";
    h += "<div class=\"ecard main\"><div class=\"et\">" + ico("search") + "<span>" + html_escape(loc.tr("empty.explore.title")) + "</span></div><div class=\"ed\">" + html_escape(loc.tr("empty.explore.body")) + "</div>" +
         btn("primary", "go|explore", "main", html_escape(loc.tr("empty.explore.btn"))) + "</div>";
    h += std::string("<div class=\"ecard dashed\">") + kDashFrame + "<div class=\"et\">" + ico("plus") + "<span>" + html_escape(loc.tr("empty.file.title")) + "</span></div><div class=\"ed\">" + html_escape(loc.tr("empty.file.body")) + "</div>" +
         btn("", "pcpick", "main", html_escape(loc.tr("pc.btn"))) + "</div>";
    h += "<div class=\"ecard sug\"><div class=\"et\"><span class=\"grow\">" + html_escape(loc.tr("empty.sug.title")) + "</span><span class=\"tag\">" + html_escape(loc.tr("empty.sug.tag")) + "</span></div><div class=\"ed\">" + html_escape(loc.tr("empty.sug.body")) + "</div>";
    h += "<div class=\"sbtns\">" + btn("small primary", "sugptbr", "main", html_escape(loc.tr("empty.sug.btn"))) + "</div></div>";
    h += "</div>";
    h += "<div class=\"rndentry\">" + rnd_button(loc) + "</div>";   // as wide as the three cards
    h += "<p class=\"muted small\">" + html_escape(loc.tr("empty.folder", {s.setup.mods_dir})) + "</p>";
    return h + "</div></div>";
}

// --- library: the list ----------------------------------------------------------------------------------------------

// The context line for a mod's row: what its state means for online play (Dusklight's "network" chip, in plain words).
std::string row_hint(const AppState& s, const Localizer& loc, const ModRow& m) {
    (void)s;
    if (!m.problem.empty()) return problem_text(loc, m);
    return loc.tr(m.online ? "hint.row.online" : "hint.row.offline", {m.name});
}

// The combined texture pack the manager makes: pinned above the mods it joins, so no order arrows, no switch, no number.
std::string merged_row_html(const AppState& s, const Localizer& loc, const ModRow& m, bool sel) {
    (void)s;
    std::string h = std::string("<div class=\"row merged") + (sel ? " sel" : "") + "\" data-act=\"sel|" + html_escape(m.name) + "\" data-nav=\"list\" data-key=\"row|" + html_escape(m.name) + "\" data-mod=\"" + html_escape(m.name) + "\" data-hint=\"" + html_escape(loc.tr("merged.why")) + "\">";
    h += "<div class=\"ord\"></div><div class=\"num\">" + ico("lock") + "</div>";
    h += "<div class=\"thumb mgd\"><span class=\"ph\">+</span></div>";
    h += "<div class=\"rinfo\"><div class=\"rname\">" + html_escape(loc.tr("merged.short")) + "</div><div class=\"rmeta\"><span class=\"tag\">" + html_escape(loc.tr(s.settling ? "merged.busy" : "merged.tag")) + "</span>";
    for (const auto& hn : m.hints)
        if (hn.severity == "warning") { h += "<span class=\"tag cf\">" + html_escape(loc.tr("tag.hint")) + "</span>"; break; }
    h += "<span class=\"muted\">" + html_escape(loc.tr("merged.why1")) + "</span></div></div><div class=\"swgap\"></div></div>";
    return h;
}

/// How the mod came to this PC, as a tag of its row and a line of its details.
std::string arrival_text(const Localizer& loc, const ModRow& m) {
    if (m.arrived.empty() || m.made_by_manager || !m.rando_code.empty()) return {};
    if (m.arrived == "file") return loc.tr("arr.file") + (m.file_kind.empty() ? "" : " (" + m.file_kind + ")");
    return loc.tr("arr." + m.arrived);
}

std::string row_html(const AppState& s, const Localizer& loc, const ModRow& m, size_t number) {
    const bool sel = s.sel == m.name;
    std::string h = std::string("<div class=\"row") + (sel ? " sel" : "") + (m.on ? "" : " off") + "\" data-act=\"sel|" + html_escape(m.name) + "\" data-nav=\"list\" data-key=\"row|" + html_escape(m.name) + "\" data-mod=\"" + html_escape(m.name) + "\" data-hint=\"" + html_escape(row_hint(s, loc, m)) + "\">";
    if (!m.color.empty()) h += "<span class=\"colorbar\" style=\"background-color:" + html_escape(m.color) + "\"></span>";
    const bool locked = s.lib.profile.usable;   // a mod profile decides: the list is read only (docs/143 2c)
    if (m.made_by_manager) return merged_row_html(s, loc, m, sel);
    if (locked) h += "<div class=\"ord\"></div>";
    else h += "<div class=\"ord\">" + (s.prompt == "ps" || s.prompt == "xbox" ? "<div class=\"okeys\">" + glyph(s, Pr::PagePrev) + glyph(s, Pr::PageNext) + "</div>" : std::string()) + "<div class=\"oarr\"><span class=\"arr up\" data-act=\"mv|" + html_escape(m.name) + "|-1\"></span><span class=\"arr down\" data-act=\"mv|" + html_escape(m.name) + "|1\"></span></div></div>";
    h += "<div class=\"num\">" + std::to_string(number) + "</div>";
    {
        const std::string ps = picture_style(s, m.catalog, m.swatch ? m.swatch : swatch_for(m.name));
        // no picture (yet): the flat colour carries the mod's first letter, so it reads as a placeholder and not as a broken image
        h += "<div class=\"thumb\" style=\"" + ps + "\">" + (ps.find("decorator") == std::string::npos ? "<span class=\"ph\">" + (m.rando_code.empty() ? html_escape(initial_of(m.name)) : ico("shuffle")) + "</span>" : std::string()) + "</div>";
    }
    // name, then where it came from in small text beside it; the tags below, the online state first; the variation on its own line
    // a file or a folder of the player's: its tag says so
    const std::string site = m.source == "Arquivo" || m.source == "Pasta" ? std::string() : source_label(loc, m.source);
    const std::string origin = version_text(m.version) + (m.version.empty() || site.empty() ? "" : " \xC2\xB7 ") + site;
    h += "<div class=\"rinfo\"><div class=\"rname split\"><span class=\"nm\">" + (is_favorite(s.ex, m.catalog) ? "<span class=\"rfav\">" + ico("mark_on") + "</span>" : std::string()) + html_escape(display_name(loc, m.name)) + "</span><span class=\"rsrc\">" + html_escape(origin) + "</span></div><div class=\"rmeta\">";
    auto net = [&](const char* cls, const char* key) { return "<span class=\"net " + std::string(cls) + "\"><span class=\"orb\"></span><span>" + html_escape(loc.tr(key)) + "</span></span>"; };
    if (!m.problem.empty()) h += net("attn", "tag.attention");
    else h += m.online ? net("on", "tag.online") : net("off", "tag.offline");
    if (!m.update.empty()) h += "<span class=\"tag upd\">" + html_escape(loc.tr("tag.newversion", {m.update})) + "</span>";
    if (const std::string a = arrival_text(loc, m); !a.empty()) h += "<span class=\"tag\">" + html_escape(a) + "</span>";
    if (has_feature(m, "patches") || has_feature(m, "program")) h += "<span class=\"tag\">" + html_escape(loc.tr("tag.program")) + "</span>";
    if (has_feature(m, "plugin")) h += "<span class=\"tag cf\">" + html_escape(loc.tr("tag.plugin")) + "</span>";
    if (m.lose > 0) h += "<span class=\"tag cf\">" + html_escape(plural(loc, "tag.loses", size_t(m.lose))) + "</span>";
    if (m.win_mods > 0) h += "<span class=\"tag\">" + html_escape(plural(loc, "tag.wins", size_t(m.win_mods))) + "</span>";
    if (!m.note.empty()) h += "<span class=\"tag nt\">" + html_escape(loc.tr("tag.note")) + "</span>";
    for (const auto& hn : m.hints)
        if (hn.severity == "warning") { h += "<span class=\"tag cf\">" + html_escape(loc.tr("tag.hint")) + "</span>"; break; }
    if (!m.needs.empty()) h += "<span class=\"tag cf\">" + html_escape(loc.tr("tag.needs")) + "</span>";
    if (m.just_updated) h += "<span class=\"tag on\">" + html_escape(loc.tr("tag.updated")) + " " + ico("check") + "</span>";
    if (m.queued) h += "<span class=\"tag nt\">" + html_escape(loc.tr("tag.queued")) + "</span>";
    if (m.adapted && !m.ours()) h += "<span class=\"tag\">" + html_escape(loc.tr("tag.adapted")) + "</span>";
    h += "</div>";
    if (m.variants.size() > 1 && m.variant >= 0 && size_t(m.variant) < m.variants.size())
        h += "<div class=\"vr\">" + html_escape(loc.tr("tag.variant", {variant_name(loc, m.variants[size_t(m.variant)])})) + "</div>";
    for (const auto& j : s.jobs)
        if (j.mod == m.name && (j.kind == "update" || j.kind == "switch" || j.kind == "reinstall" || j.kind == "uninstall" || j.kind == "fix"))
            h += "<div class=\"rowbar\"><div class=\"bar\"><i style=\"width:" + std::to_string(job_percent(j)) + "%\"></i></div><span>" + std::to_string(job_percent(j)) + "%</span></div>";
    h += "</div>";
    const std::string state = "<div class=\"swl\">" + html_escape(loc.tr(m.on ? "row.on" : "row.off")) + "</div>";
    if (locked) h += std::string("<div class=\"swc\"><div class=\"switch locked") + (m.on ? " on" : "") + "\" data-hint=\"" + html_escape(loc.tr("hint.row.locked")) + "\"><span class=\"knob\"></span></div>" + state + "</div>" + ico("lock") + "</div>";
    else h += "<div class=\"swc\"><div class=\"swb\">" + (s.prompt == "ps" || s.prompt == "xbox" ? "<span class=\"okey\">" + glyph(s, Pr::Toggle) + "</span>" : std::string()) + "<div class=\"switch" + (m.on ? " on" : "") +
              "\" data-act=\"tog|" + html_escape(m.name) + "\"><span class=\"knob\"></span></div></div>" + state + "</div></div>";
    return h;
}

/// The core's sentence for a hint, in the UI language (it carries both; the English one is the fallback when there is no Portuguese).
static std::string hint_text(const Localizer& loc, const ModHint& hn) {
    const bool pt = loc.language().compare(0, 2, "pt") == 0;
    if (pt) return hn.text_pt.empty() ? hn.text_en : hn.text_pt;
    return hn.text_en.empty() ? hn.text_pt : hn.text_en;
}

std::string hints_html(const Localizer& loc, const ModRow& m, const std::vector<ModRow>& mods) {
    std::string h;
    for (const auto& hn : m.hints)
        if (hn.code == "mod.unread_files" && !m.name.empty() && m.rando_code.empty() && !m.made_by_manager) continue;   // under the facts: nothing to do about it
        else if (hn.other.empty()) h += notice(hn.severity == "warning" ? "warn" : "info", hn.severity == "warning" ? "!" : "i", html_names(hint_text(loc, hn), mods), "");
        else {
            std::string what = hn.files ? plural(loc, "hint.files", hn.files) : std::string();
            if (!hn.pictures.empty()) what += (what.empty() ? "" : " " + loc.tr("and") + " ") + plural(loc, "hint.pictures", hn.pictures.size());
            const std::string above = mod_name(display_name(loc, hn.other)), mine = mod_name(display_name(loc, m.name));
            h += notice("warn", "!", html_names(loc.tr("hint.covers", {above, what, mine}) + (hn.lock_on_mark ? " " + loc.tr("hint.mark") : std::string())) + "<div class=\"nbtn\">" + btn("small", "stab|files|go", "side", html_escape(loc.tr("hint.see"))) + "</div>", "");
        }
    return h;
}

std::string side_html(const AppState& s, const Localizer& loc, const ModRow& m) {
    if (m.made_by_manager) {
        std::string g = "<div class=\"phead\"><div class=\"pthumb mgd\"><span class=\"ph\">+</span></div><div class=\"ptitle\"><h2 class=\"h20\">" + html_escape(loc.tr("merged.short")) +
                        "</h2><div class=\"by\">" + html_escape(loc.tr("merged.tag")) + "</div></div></div>";
        g += "<p>" + html_escape(loc.tr("merged.why")) + "</p><div class=\"muted small tight\">" + html_escape(loc.tr("merged.detail")) + "</div>";
        g += hints_html(loc, m, s.lib.mods);
        g += btn("small sec", "openfolder|" + m.name, "side", ico("folder") + html_escape(loc.tr("openfolder")));
        return g;
    }
    if (!m.rando_code.empty()) return random_side_html(s, loc, m) + hints_html(loc, m, s.lib.mods);
    std::string h = "<div class=\"phead\"><div class=\"pthumb\" style=\"" + picture_style(s, m.catalog, m.swatch ? m.swatch : swatch_for(m.name)) + "\">" +
                    (picture_style(s, m.catalog, 0).find("decorator") == std::string::npos ? "<span class=\"ph\">" + html_escape(initial_of(m.name)) + "</span>" : std::string()) + "</div><div class=\"ptitle\"><h2 class=\"h20\">" + html_escape(display_name(loc, m.name)) + "</h2>";
    // where it came from, its version, who made it and its page: on every tab
    h += "<div class=\"by\">" + html_escape(source_label(loc, m.source)) + (m.version.empty() ? "" : " · " + html_escape(version_text(m.version)));
    const std::string page = library_page_of(s, m), owner = github_owner(page);
    const CatalogRow* cr = m.catalog.empty() ? nullptr : find_catalog_row(s.ex, m.catalog);
    auto out = [&](const std::string& act, const std::string& text) { return " · <span class=\"nw\">" + html_escape(loc.tr("ex.by_pre")) + " " + "<span class=\"link ext\" data-act=\"" + html_escape(act) + "\" data-nav=\"side\">" + html_escape(text) + " " + ico("globe") + "</span></span>"; };
    if (m.catalog.compare(0, 6, "nexus-") == 0) { if (cr && !cr->author.empty()) h += out("nxauthor|" + m.catalog, cr->author); }
    else if (!owner.empty()) h += out("ghauthor|" + m.name, owner);
    if (!page.empty()) h += "<div class=\"pg2\"><span class=\"link ext\" data-act=\"" + html_escape("modpage|" + m.name) + "\" data-nav=\"side\">" + html_escape(loc.tr(owner.empty() ? "nx.page_on" : "gh.page_on")) + " " + ico("globe") + "</span></div>";
    h += "</div></div></div>";
    // decision 9: the actions that act on the whole mod sit at the top of the panel
    // Reinstall puts the same version back (from the kept archive, else the same release); hidden, with the reason, when neither exists
    const bool busy_now = job_for(s, m.name) != nullptr;
    h += "<div class=\"sbtns tight topact\">";
    if (!m.reinstall_how.empty()) h += btn(busy_now ? "small sec disabled" : "small sec", "reinstall|" + m.name, "side", ico("refresh") + html_escape(loc.tr("reinstall")), busy_now);
    h += btn("small sec", "openfolder|" + m.name, "side", ico("folder") + html_escape(loc.tr("openfolder"))) + btn("small danger", "rm|" + m.name, "side", ico("trash") + html_escape(loc.tr("uninstall"))) + (m.catalog.empty() ? std::string() : favorite_button(s, loc, m.catalog)) + "</div>";
    if (m.reinstall_how.empty() && !m.reinstall_why.empty() && loc.has("reinstall.why." + m.reinstall_why))
        h += "<div class=\"muted small whynote\">" + html_escape(loc.tr("reinstall.why." + m.reinstall_why)) + "</div>";
    h += missing_block_html(loc, m);
    h += "<div class=\"stabs\">";
    struct T { const char* k; const char* key; };
    for (const T t : {T{"det", "details"}, T{"page", "pagetab"}, T{"files", "files"}, T{"img", "images"}, T{"notes", "notes"}}) {
        if (std::string(t.k) == "page" && m.catalog.empty()) {   // a mod from a file has no page in the catalog: the tab is there, off, and says why
            h += "<div class=\"stab disabled\" data-hint=\"" + html_escape(loc.tr("page.none")) + "\">" + html_escape(loc.tr(t.key)) + "</div>";
            continue;
        }
        h += std::string("<div class=\"stab") + (s.stab == t.k ? " cur" : "") + "\" data-act=\"stab|" + t.k + "\" data-nav=\"side\">" + html_escape(loc.tr(t.key)) + "</div>";
    }
    h += "</div>";
    if (s.stab == "page" && !m.catalog.empty()) return h + catalog_page_html(s, loc, m.catalog);

    if (s.stab == "det") {
        if (!m.problem.empty()) {
            std::string extra;
            if (m.can_fix) extra = btn("small", "fix|" + m.name, "side", html_escape(loc.tr("fixit")));
            h += notice("warn", "!", "<b>" + html_escape(loc.tr("attn.title")) + "</b> " + html_escape(problem_text(loc, m)), extra);
            if (m.compat.convertible) h += "<div class=\"small muted tight\">" + html_escape(loc.tr("compat.convert.auto")) + "</div>";
        }
        if (m.adapted && m.ours()) h += notice("info", "i", "<span class=\"small\">" + loc.tr("ex.gen.note") + "</span>");
        else if (m.adapted) h += notice("info", "i", "<span class=\"small\"><b>" + html_escape(loc.tr("tag.adapted")) + ".</b> " + html_escape(loc.tr("adapted.done")) + "</span>");
        h += hints_html(loc, m, s.lib.mods);
        std::string spare;
        for (const auto& hn : m.hints)
            if (hn.code == "mod.unread_files") spare = "<div class=\"muted small tight spare\">" + html_escape(loc.tr("hint.spare")) + "</div>";
        h += "<div class=\"kv\"><div>" + html_escape(loc.tr("kv.version")) + "</div><div>" + html_escape(m.version.empty() ? loc.tr("kv.noversion") : m.version);
        if (!m.update.empty()) h += " <span class=\"goldhi\">→ " + html_escape(m.update) + "</span>";
        h += "</div>";
        h += "<div>" + html_escape(loc.tr("kv.changes")) + "</div><div>" + html_escape(m.areas.empty() ? std::string("-") : [&] {
            std::vector<std::string> shown;   // player words, each once ("sfx" and "sound" are both "Sons"; a folder name nobody knows is "Outros")
            for (const auto& code : m.areas) {
                const std::string w = loc.has("area." + code) ? loc.tr("area." + code) : loc.tr("area.other");
                if (std::find(shown.begin(), shown.end(), w) == shown.end()) shown.push_back(w);
            }
            std::string a;
            for (size_t i = 0; i < shown.size(); ++i) a += (i ? ", " : "") + shown[i];
            return a;
        }()) + "</div>";
        h += "<div>" + html_escape(loc.tr("kv.online")) + "</div><div>" + (m.online ? "<span class=\"okc\">" + html_escape(loc.tr("kv.online.yes")) + "</span>" : "<span class=\"warnc\">" + html_escape(loc.tr("kv.online.no")) + "</span>") + "</div>";
        if (!m.online) {
            std::string what;   // what it touches, once, in one sentence; the maps get their own line (the surprising one)
            bool maps = false;
            for (const auto& w : m.why_offline) {
                if (!loc.has("offline.what." + w)) continue;
                what += (what.empty() ? "" : ", ") + loc.tr("offline.what." + w);
                maps = maps || w == "maps";
            }
            if (!what.empty()) h += "<div></div><div class=\"muted small\">" + html_escape(loc.tr("offline.touches", {what})) + (maps ? " " + html_escape(loc.tr("offline.maps.note")) : std::string()) + "</div>";
        }
        h += "<div>" + html_escape(loc.tr("kv.coop")) + "</div><div><span class=\"okc\">" + html_escape(loc.tr("kv.coop.yes")) + "</span></div>";
        if (!m.features.empty()) {
            std::string f;
            for (const auto& code : m.features)
                if (loc.has("feat." + code)) f += "<div class=\"small\">" + html_escape(loc.tr("feat." + code)) + "</div>";
            if (!f.empty()) h += "<div>" + html_escape(loc.tr("kv.brings")) + "</div><div>" + f + "</div>";
        }
        if (const std::string a = arrival_text(loc, m); !a.empty()) h += "<div>" + html_escape(loc.tr("kv.arrived")) + "</div><div>" + html_escape(a) + "</div>";
        h += "<div>" + html_escape(loc.tr("kv.files")) + "</div><div>" + std::to_string(m.files) + "</div>";
        h += "</div>" + spare;
        h += adapted_card_html(s, loc, m);

        if (const Job* uj = job_for(s, m.name, "update")) {
            h += "<div class=\"sect\">" + html_escape_up(loc.tr("upd.progress", {m.update})) + "</div>" + job_bar(loc, *uj);
            h += "<div class=\"sbtns tight\">" + btn("small ghost", "cancel|" + std::to_string(uj->id), "side", html_escape(loc.tr("cancel"))) + "</div><div class=\"muted small\">" + html_escape(loc.tr("upd.safe", {m.version})) + "</div>";
        } else if (!m.update.empty()) {
            h += "<div class=\"sbtns\">" + btn("primary", "upd|" + m.name, "side", ico("down") + html_escape(loc.tr("upd.to", {m.update}))) + btn("small ghost", "ignore|" + m.name, "side", html_escape(loc.tr("upd.ignore"))) + "</div>";
            auto up = s.updates.find(m.name);
            if (up != s.updates.end() && up->second.digest_missing) h += notice("warn", "!", "<span class=\"small\">" + html_escape(loc.tr("unv.short")) + "</span>");
            h += "<div class=\"muted small tight\">" + html_escape(loc.tr("upd.point")) + "</div>";
        }
        if (m.generated) {
            h += notice("info", "i", "<span class=\"small\">" + loc.tr("ex.gen.note") + " " + html_escape(loc.tr("ex.gen.rebuild")) + "</span>");
            auto parse = [&](const std::string& key) {
                const std::string want = key + "=";
                const size_t at = m.options.find(want);
                if (at == std::string::npos) return std::string();
                const size_t end = m.options.find(';', at);
                return m.options.substr(at + want.size(), end == std::string::npos ? std::string::npos : end - at - want.size());
            };
            const std::string fonts = parse("fonts");
            if (const Job* sj = job_for(s, m.name, "switch")) {
                h += job_bar(loc, *sj);
            } else {
                h += "<div class=\"sect\">" + html_escape_up(loc.tr("gen.fonts.title")) + "</div><div class=\"sbtns\">";
                for (const char* ch : {"original", "novas"})
                    h += btn(std::string("small") + (fonts == ch ? " primary" : ""), std::string("genopt|") + m.name + "|fonts|" + ch, "side", html_escape(loc.tr(std::string("gen.fonts.") + ch)));
                h += "</div>";
            }
        }
        if (m.variants.size() > 1) {
            h += "<div class=\"sect\">" + html_escape_up(loc.tr("var.title")) + "</div>";
            if (const Job* sj = job_for(s, m.name, "switch")) {
                h += job_bar(loc, *sj);
            } else {
                for (size_t i = 0; i < m.variants.size(); ++i) {
                    const bool cur = int(i) == m.variant;
                    h += std::string("<div class=\"opt") + (cur ? " cur" : "") + "\" data-act=\"var|" + html_escape(m.name) + "|" + std::to_string(i) + "\" data-nav=\"side\"><span class=\"rad\"></span><div><b>" + html_escape(variant_name(loc, m.variants[i])) + "</b>" +
                         (cur ? " <span class=\"tag on\">" + html_escape(loc.tr("var.inuse")) + "</span>" : "") + "</div></div>";
                }
                h += "<div class=\"muted small\">" + html_escape(loc.tr("var.note", {std::to_string(m.variants.size())})) + "</div>";
            }
        }
        h += "<div class=\"sect\">" + html_escape_up(loc.tr("more")) + "</div><div class=\"sbtns\">";
        // a mod that came from a file or a folder can be tied to its Nexus page, so it gets update notices
        if ((m.source == "Arquivo" || m.source == "Pasta") && !m.generated && m.catalog.empty()) h += btn("small", "nxlink|" + m.name, "side", ico("flag") + html_escape(loc.tr("nxl.title")));
        h += btn("small", "go|restore", "side", ico("undo") + html_escape(loc.tr("rp.see")));
        h += "</div>";
    } else if (s.stab == "files") {
        h += "<p class=\"small\">" + html_escape(plural(loc, "files.intro", m.file_rows.size())) + "</p><div class=\"files\">";
        for (const auto& f : m.file_rows) {
            h += "<div><span class=\"" + std::string(f.lost ? "l" : "w") + "\">" + (f.lost ? "×" : "+") + "</span><span class=\"fp\">" + html_escape(f.path) + "</span>";
            if (f.lost) h += "<span class=\"l\">" + html_escape(f.other) + "</span>";
            else if (!f.other.empty()) h += "<span class=\"muted\">" + html_escape(loc.tr("files.over", {f.other})) + "</span>";
            h += "</div>";
        }
        h += "</div>";
        if (m.files_hidden) h += "<div class=\"muted small tight\">" + html_escape(loc.tr("files.more", {std::to_string(m.files_hidden)})) + "</div>";
        for (const auto& hn : m.hints) {
            if (!hn.pictures.empty()) {
                constexpr size_t kMost = 40;
                std::string names;
                for (size_t i = 0; i < hn.pictures.size() && i < kMost; ++i) names += (i ? ", " : "") + hn.pictures[i];
                if (hn.pictures.size() > kMost) names += " " + loc.tr("files.pics.more", {std::to_string(hn.pictures.size() - kMost)});
                h += "<div class=\"sect\">" + html_escape_up(loc.tr("files.pics", {display_name(loc, hn.other)})) + "</div><div class=\"small muted fp\">" + html_escape(names) + "</div>";
            }
            if (hn.code == "mod.unread_files") h += "<div class=\"sect\">" + html_escape_up(loc.tr("files.spare")) + "</div><div class=\"small muted\">" + html_escape(hint_text(loc, hn)) + "</div>";
        }
        if (m.lose > 0 && !m.lose_to.empty()) {
            h += notice("warn", "!", "<span class=\"small\">" + html_names(loc.tr("files.moveup", {mod_name(m.lose_to)})) + "</span>");
            h += "<div class=\"sbtns\">" + btn("small", "above|" + m.name, "side", html_escape(loc.tr("files.moveup.btn"))) + "</div>";
        }
        if (m.merged > 0) h += "<div class=\"muted small tight\">" + html_escape(loc.tr("files.merged", {std::to_string(m.merged)})) + "</div>";
        h += "<div class=\"sect\">" + html_escape_up(loc.tr("files.result")) + "</div><div class=\"small muted\">" + html_escape(loc.tr("files.result.body")) + "</div>";
    } else if (s.stab == "img") {
        const std::string key = media_key(m), pictures = gallery_html(s, loc, key);
        const auto g = s.media.find(key);
        h += !pictures.empty() ? pictures : "<p class=\"small\">" + html_escape(loc.tr(g != s.media.end() && g->second.loading ? "img.loading" : "img.none")) + "</p>";
    } else {
        h += "<div class=\"sect\">" + html_escape_up(loc.tr("notes.note")) + "</div><textarea id=\"note-input\" data-mod=\"" + html_escape(m.name) + "\" placeholder=\"" + html_escape(loc.tr("notes.placeholder")) + "\" data-nav=\"side\">" + html_escape(m.note) + "</textarea>";
        h += "<div class=\"sect\">" + html_escape_up(loc.tr("notes.color")) + "</div><div class=\"swatches\">";
        for (const char* col : {"", "#5e7d3b", "#c9a45c", "#8a3227", "#3b6a8a", "#6b4d8a"})
            h += std::string("<span class=\"sw") + (m.color == col ? " cur" : "") + "\" data-act=\"color|" + col + "\" data-nav=\"side\" style=\"background-color:" + (*col ? col : "#2a261e") + "\"></span>";
        h += "</div><div class=\"sect\">" + html_escape_up(loc.tr("notes.group")) + "</div><div class=\"chips\">";
        std::set<std::string> groups;
        for (const auto& o : s.lib.mods)
            if (!o.group.empty()) groups.insert(o.group);
        h += std::string("<span class=\"chip") + (m.group.empty() ? " cur" : "") + "\" data-act=\"group|\" data-nav=\"side\">" + html_escape(loc.tr("notes.nogroup")) + "</span>";
        for (const auto& g : groups)
            h += std::string("<span class=\"chip") + (m.group == g ? " cur" : "") + "\" data-act=\"group|" + html_escape(g) + "\" data-nav=\"side\">" + html_escape(g) + "</span>";
        h += "<span class=\"chip\" data-act=\"newgroup\" data-nav=\"side\">+ " + html_escape(loc.tr("newgroup")) + "</span></div>";
        h += "<p class=\"small muted\">" + html_escape(loc.tr("notes.only")) + "</p>";
    }
    return h;
}

std::string library_html(const AppState& s, const Localizer& loc) {
    if (!s.lib_loaded && s.lib.mods.empty()) return "<div class=\"body\"><div class=\"main\"><p class=\"reading\">" + html_escape(loc.tr("lib.reading")) + "</p></div></div>";
    if (s.lib.mods.empty()) return empty_html(s, loc);
    size_t on = 0, offline = 0;
    for (const auto& m : s.lib.mods) {
        if (m.made_by_manager) continue;   // built from the player's mods: never counted or named
        if (m.on) ++on;
        if (m.on && !m.online && m.problem.empty()) ++offline;
    }

    std::string h = "<div class=\"body\"><div class=\"main\">";
    if (s.found_notice) {
        size_t attn = 0;
        for (const auto& m : s.lib.mods)
            if (!m.problem.empty()) ++attn;
        h += notice("info", "i", "<b>" + html_escape(plural(loc, "found.title", player_mods(s))) + "</b> <span class=\"nlong\">" + html_escape(attn ? loc.tr("found.some", {std::to_string(attn), std::to_string(player_mods(s) - attn)}) : loc.tr("found.ready")) + " " + html_escape(loc.tr("found.source")) + "</span>",
                    btn("small", "foundok", "main", html_escape(loc.tr("understood"))));
        size_t shown = 0;
        for (const auto& m : s.lib.mods)
            if (!m.problem.empty()) {
                std::string extra = m.can_fix ? btn("small", "fix|" + m.name, "main", html_escape(loc.tr("fixit"))) : btn("small", "openfolder|" + m.name, "main", html_escape(loc.tr("openfolder")));
                const std::string one = notice("warn", "!", "<b>" + html_escape(loc.tr("attn.named", {display_name(loc, m.name)})) + "</b> <span class=\"nlong\">" + html_escape(problem_text(loc, m)) + "</span>", extra);
                h += shown++ ? std::string(one).replace(one.find("notice warn"), 11, "notice warn nextra") : one;   // a short window shows one; the rows are tagged
            }
    }
    if (s.first_done) {
        const bool any_on = on > 0;
        h += notice("ok", ico("check"), "<b>" + html_escape(loc.tr(any_on ? "first.title.on" : "first.title.off")) + "</b> " + loc.tr(any_on ? "first.body.on" : "first.body.off"), btn("small", "firstok", "main", html_escape(loc.tr("close"))));
    }
    if (s.lib.profile.present) {
        const ProfileInfo& pf = s.lib.profile;
        if (pf.usable) {
            h += notice("info", "i", "<b>" + html_escape(loc.tr("profile.active.title")) + "</b> " + loc.tr("profile.active.body", {html_escape(pf.file_name)}));
        } else {
            const std::string why_key = "profile.why." + pf.why_code;
            h += notice("warn", "!", "<b>" + html_escape(loc.tr("profile.unused.title")) + "</b> " + loc.tr("profile.unused.body", {html_escape(pf.file_name), html_escape(loc.has(why_key) ? loc.tr(why_key) : pf.why_code)}));
        }
        if (!pf.missing.empty()) {
            std::string names;
            for (size_t i = 0; i < pf.missing.size(); ++i) names += (i ? ", " : "") + pf.missing[i];
            h += notice("warn", "!", html_escape(loc.tr("profile.missing", {names})));
        }
        if (!pf.plugins.empty()) {
            std::string body = "<b>" + html_escape(loc.tr("plug.title")) + "</b> " + html_escape(loc.tr("plug.intro"));
            for (const auto& pl : pf.plugins) body += "<div class=\"small\"><b>" + html_escape(pl.name) + "</b>: " + html_escape(loc.tr("plug." + pl.status)) + "</div>";
            h += notice("warn", "!", body);
        }
    }
    if (s.lib.game_running && !s.game_notice_dismissed)
        h += notice("warn", "!", "<b>" + html_escape(loc.tr("open.title")) + "</b> " + html_escape(loc.tr("open.body")), btn("small", "gameclosed", "main", html_escape(loc.tr("open.closed"))));
    h += "<div class=\"actions three\">";
    size_t ready = 0, held = 0;   // held: ignored by the player, or without the author's check code: never part of "update all"
    for (const auto& m : s.lib.mods)
        if (!m.update.empty()) {
            auto it = s.updates.find(m.name);
            ++(it != s.updates.end() && (it->second.digest_missing || it->second.ignored) ? held : ready);
        }
    if (ready) h += big_button("bred", "updall", "down", loc.tr("lib.updall", {std::to_string(ready)}), loc.tr("lib.updall.sub"));
    else if (held) h += big_button("bplain", "updcentre", "update", loc.tr("lib.updsee", {std::to_string(held)}), loc.tr("lib.updsee.sub"));
    else h += big_button("bplain", "updcentre", "update", loc.tr("lib.updcheck"), loc.tr("lib.updcheck.sub"));
    h += rnd_button(loc);
    if (on > 0) h += big_button("bgreen", "coopshare", "share", loc.tr("coop.btn"), loc.tr("coop.btn.sub"));
    h += "</div>";
    h += "<div class=\"pane coop\"><div class=\"scroll\" id=\"listscroll\"><div class=\"muted small hint\">" + loc.tr("list.hint") + "</div>";
    std::string last_group = "\x01";
    size_t n = 0;
    for (const auto& m : s.lib.mods) {
        if (m.group != last_group) {
            if (!m.group.empty() || last_group != "\x01") h += "<div class=\"sep\"><span>" + html_escape(m.group.empty() ? loc.tr("group.none") : upper_utf8(m.group)) + "</span><span class=\"line\"></span></div>";
            last_group = m.group;
        }
        h += row_html(s, loc, m, ++n);
    }
    h += "</div>" + coop_banner_html(loc, offline > 0, on, player_mods(s), s.prompt == "kbm" ? std::string() : glyph(s, Pr::Filters), s.done_btn == "refreshlib", s.prompt == "kbm" ? std::string() : glyph(s, Pr::Fog)) + "</div></div><div class=\"side\"><div class=\"sidein\" id=\"sidescroll\">";
    const ModRow* sel = find_mod(s, s.sel);
    if (!sel) sel = &s.lib.mods.front();
    h += side_html(s, loc, *sel);
    return h + "</div></div></div>";
}

// --- restore --------------------------------------------------------------------------------------------------------

std::string restore_html(const AppState& s, const Localizer& loc) {
    const int64_t now = int64_t(std::time(nullptr));
    std::string h = "<div class=\"body\"><div class=\"main\"><div class=\"actions\">" + big_button("bred wide", "rpnew", "flag", loc.tr("rp.create"), loc.tr("rp.intro")) + "</div><div class=\"pane\"><div class=\"scroll\" id=\"listscroll\">";
    if (s.restore.empty()) h += "<p class=\"muted\">" + html_escape(loc.tr(s.restore_loaded ? "rp.none" : "rp.reading")) + "</p>";
    for (size_t i = 0; i < s.restore.size(); ++i) {
        const auto& r = s.restore[i];
        const RestoreGroup g = restore_group(loc, s.restore, i, now);
        const std::string label = g.merge ? loc.tr("rp.merged.group") : restore_label(loc, r), when = when_text(loc, r.created_unix, now);
        const size_t same = g.last - g.first, first = i;
        i = g.last;   // the older, identical ones are folded into this row
        const bool sel = int(first) <= s.rsel && s.rsel <= int(g.last);
        const std::string go_to = std::to_string(g.last);   // a folded row stands for the OLDEST of its points: the state before that batch of automatic steps
        h += std::string("<div class=\"rp") + (sel ? " sel" : "") + "\" data-act=\"rsel|" + go_to + "\"><div class=\"when\">" + html_escape(when) +
             "</div><div class=\"rinfo\"><div class=\"rname rn2\" title=\"" + html_escape(label) + "\">" + html_escape(label) + "</div><div class=\"rmeta\"><span>" + html_escape(loc.tr("rp.count", {std::to_string(r.on), std::to_string(r.mods)})) + "</span>" +
             (r.automatic ? "<span class=\"tag\">" + html_escape(loc.tr("rp.auto")) + "</span>" : "<span class=\"tag upd\">" + html_escape(loc.tr("rp.byyou")) + "</span>") +
             (same ? " <span class=\"tag\">" + html_escape(loc.tr(g.merge ? "rp.same.merge" : "rp.same", {std::to_string(same + 1)})) + "</span>" : std::string()) + "</div></div>" +
             btn("small", "rpgo|" + go_to, "list", ico("undo") + html_escape(loc.tr("rp.go"))) + btn("small rpbin", "rpdel|" + go_to, "list", ico("trash")) + "</div>";
    }
    h += "</div></div></div><div class=\"side\"><div class=\"sidein\" id=\"sidescroll\">";
    if (!s.restore.empty() && size_t(s.rsel) < s.restore.size()) {
        const auto& r = s.restore[size_t(s.rsel)];
        h += "<div class=\"sect\">" + html_escape_up(loc.tr("rp.changes")) + "</div><h2 class=\"h20\">" + html_escape(restore_label(loc, r)) + "</h2><div class=\"by\">" + html_escape(when_text(loc, r.created_unix, now)) + "</div><div class=\"files\">";
        for (const auto& d : s.diff) {
            if (is_merged_mod_name(d.name)) continue;   // made again from the mods, not restored
            const char cls = d.sign == '+' ? 'w' : d.sign == '-' ? 'l' : d.sign == '~' ? 'g' : 'm';
            const char* shown = d.sign == '+' ? "+" : d.sign == '-' ? "−" : d.sign == '~' ? "~" : "=";
            h += std::string("<div><span class=\"") + cls + "\">" + shown + "</span><span class=\"fp\">" + html_escape(display_name(loc, d.name)) + "</span><span class=\"muted\">" + html_escape(loc.tr(d.detail_key)) + "</span></div>";
        }
        h += "</div>";
    }
    h += "<p class=\"small\">" + html_escape(loc.tr("rp.undoable")) + "</p><div class=\"sect\">" + html_escape_up(loc.tr("rp.autos")) + "</div><p class=\"small muted\">" + html_escape(loc.tr("rp.autos.body")) + "</p></div></div></div>";
    return h;
}

}  // namespace

std::string view_screen(const AppState& s, const Localizer& loc) {
    switch (s.screen) {
        case Screen::Setup: return setup_html(s, loc);
        case Screen::Library: return library_html(s, loc);
        case Screen::Explore: return explore_html(s, loc);
        case Screen::Collections: return collections_html(s, loc);
        case Screen::Restore: return restore_html(s, loc);
    }
    return {};
}

// --- modals ---------------------------------------------------------------------------------------------------------

namespace {
std::string modal_body(const AppState& s, const Localizer& loc) {
    const Modal& m = s.modal;
    auto foot = [](const std::string& inner) { return "<div class=\"mb\">" + inner + "</div>"; };
    switch (m.kind) {
        case ModalKind::None: return {};
        case ModalKind::Randomizer:
        case ModalKind::RandoDone:
        case ModalKind::RandoSpoiler: return random_modal_html(s, loc);
        case ModalKind::CatalogOptions:
        case ModalKind::Unverified:
        case ModalKind::CatalogSources:
        case ModalKind::NexusLogin:
        case ModalKind::NexusSite:
        case ModalKind::NexusLink:
        case ModalKind::NxmConfirm: return catalog_modal_html(s, loc);
        case ModalKind::Requirements:
        case ModalKind::Needs:
        case ModalKind::CollectionNeeds:
        case ModalKind::Queue:
        case ModalKind::QueueManual: return requirement_modal_html(s, loc);
        case ModalKind::SoulbrandtUpdate:
        case ModalKind::SelfUpdate:
        case ModalKind::SelfUpdating:
        case ModalKind::SelfUpdateFailed: return update_modal_html(s, loc);
        case ModalKind::Play: {
            size_t on = 0;
            for (const auto& r : s.lib.mods) on += r.on && !r.made_by_manager;
            return "<h3>" + html_escape(loc.tr("play.title")) + "</h3><p>" + html_escape(on ? plural(loc, "play.body", on) : loc.tr("play.body.none")) + "</p><p class=\"small muted\">" + html_escape(loc.tr("play.note")) + "</p>" +
                   foot("<div class=\"optrow rtick ask\" data-act=\"playnoask\" data-nav=\"modal\"><span class=\"switch" + std::string(s.play_noask ? " on" : "") + "\"><span class=\"knob\"></span></span><div class=\"grow\">" + html_escape(loc.tr("play.noask")) + "</div></div>" + btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("primary", "playok", "modal", ico("play") + html_escape(loc.tr("play"))));
        }
        case ModalKind::Clash: {
            const std::string a = display_name(loc, m.arg), b = display_name(loc, m.install_name);
            std::string above;
            int on = 0;
            for (const auto& r : s.lib.mods) {
                if (r.name == m.arg || r.name == m.install_name) on += r.on;
                if (r.name == m.arg)
                    for (const auto& c : r.clash)
                        if (c.name == m.install_name) above = c.above;
            }
            return "<h3>" + html_escape(loc.tr("clash.title")) + "</h3><p><b>" + html_escape(a) + "</b> " + html_escape(loc.tr("clash.and")) + " <b>" + html_escape(b) + "</b> " + html_escape(loc.tr("clash.body")) +
                   "</p>" + (m.input.empty() ? std::string() : "<p>" + html_names(m.input, s.lib.mods) + "</p>") + "<p>" +
                   html_names(above.empty() ? loc.tr("clash.risk") : loc.tr("clash.order", {mod_name(display_name(loc, above))})) + "</p><div class=\"qlist\">" +
                   btn("sec", "clashboth", "modal", html_escape(loc.tr(on == 2 ? "clash.both.keep" : "clash.both"))) + btn("sec", "clashkeep|" + m.arg, "modal", html_escape(loc.tr("clash.keep", {a}))) +
                   btn("sec", "clashkeep|" + m.install_name, "modal", html_escape(loc.tr("clash.keep", {b}))) + "</div>" +
                   foot(btn("ghost", "close", "modal", html_escape(loc.tr(on == 2 ? "clash.later" : "cancel"))));
        }
        case ModalKind::Reinstall:
            return "<h3>" + html_escape(loc.tr("reinstall.title", {display_name(loc, m.arg)})) + "</h3><p>" + html_escape(loc.tr("reinstall.body")) + "</p>" +
                   foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("primary", "reinstallok|" + m.arg, "modal", ico("refresh") + html_escape(loc.tr("reinstall"))));
        case ModalKind::Uninstall:
            return "<h3>" + html_escape(loc.tr("rm.title", {m.arg})) + "</h3><p>" + html_escape(loc.tr("rm.body")) + "</p>" + random_remove_warning(s, loc, m.arg) +
                   foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("danger", "rmok|" + m.arg, "modal", ico("trash") + html_escape(loc.tr("uninstall"))));
        case ModalKind::Gone: {
            const auto& g = s.lib.gone;
            const size_t back = size_t(std::count_if(g.begin(), g.end(), [](const GoneMod& x) { return !x.reinstall_how.empty(); }));
            std::string h = "<h3>" + html_escape(loc.tr(g.size() == 1 ? "gone.title" : "gone.title.many")) + "</h3>";
            if (g.size() == 1) h += "<p>" + loc.tr("gone.body", {html_escape(display_name(loc, g[0].name))}) + "</p>";
            else {
                h += "<p>" + html_escape(loc.tr("gone.body.many")) + "</p><div class=\"gonelist\">";
                for (size_t i = 0; i < g.size() && i < 8; ++i) h += "<div><b>" + html_escape(display_name(loc, g[i].name)) + "</b></div>";
                if (g.size() > 8) h += "<div class=\"muted\">" + html_escape(loc.tr("gone.more", {std::to_string(g.size() - 8)})) + "</div>";
                h += "</div>";
            }
            const bool web = std::any_of(g.begin(), g.end(), [](const GoneMod& x) { return x.reinstall_how == "github"; });
            h += notice("info", "i", html_escape(loc.tr(!back ? "gone.nocopy" : back < g.size() ? "gone.some" : web ? "gone.web" : "gone.copy")));
            return h + foot((back ? btn("sec", "goneback", "modal", ico("undo") + html_escape(loc.tr(back > 1 ? "gone.back.many" : "reinstall"))) : std::string()) +
                            btn("primary", "close", "modal", html_escape(loc.tr("gone.ok"))));
        }
        case ModalKind::OwnRandomizer:
            return "<h3>" + html_escape(loc.tr("ownrnd.title")) + "</h3><p>" + html_escape(loc.tr("fail.rnd")) + "</p>" + notice("warn", "!", html_escape(loc.tr("ownrnd.note"))) +
                   foot(btn("primary", "errrnd", "modal", ico("shuffle") + html_escape(loc.tr("fail.rnd.go"))) + btn("sec", "ownrndgo", "modal", ico("down") + html_escape(loc.tr("ownrnd.anyway"))) +
                        btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))));
        case ModalKind::WrongGame:
            return "<h3>" + html_escape(loc.tr("wg.title")) + "</h3><p>" + loc.tr(m.pick ? "wg.body.ps5" : "wg.body", {html_escape(m.arg)}) + "</p>" + notice("warn", "!", html_escape(loc.tr("wg.note"))) +
                   (detail::item_randomizer(m.arg) ? notice("info", ico("shuffle"), html_escape(loc.tr("fail.rnd")), btn("small", "errrnd", "modal", html_escape(loc.tr("fail.rnd.go")))) : std::string()) +
                   foot(btn("ghost", "close", "modal", html_escape(loc.tr("wg.keep"))) + btn("danger", "rmok|" + m.arg, "modal", ico("trash") + html_escape(loc.tr("wg.remove"))));
        case ModalKind::InstallVariants: {
            if (m.giving_up)
                return "<h3>" + html_escape(loc.tr("vx.title")) + "</h3><p>" + loc.tr("vx.body", {html_escape(m.install_name)}) + "</p>" + notice("warn", "!", "<b>" + html_escape(loc.tr("vx.deleted")) + "</b>") +
                       foot(btn("ghost", "close", "modal", ico("back") + html_escape(loc.tr("vx.back"))) + btn("danger", "vdrop", "modal", ico("trash") + html_escape(loc.tr("vx.go"))));
            std::string h = "<h3>" + html_escape(loc.tr("vm.title", {std::to_string(m.variants.size())})) + "</h3><p>" + loc.tr("vm.body", {html_escape(m.install_name)}) + "</p>";
            h += "<div class=\"sect\">" + html_escape_up(loc.tr("vm.pick")) + "</div>";
            for (const auto& v : m.variants)
                h += std::string("<div class=\"opt") + (m.pick == v.index ? " cur" : "") + "\" data-act=\"vpick|" + std::to_string(v.index) + "\" data-nav=\"modal\"><span class=\"rad\"></span><div><b>" + html_escape(variant_name(loc, v.label)) + "</b><div class=\"vmeta\">" +
                     "<span class=\"net " + std::string(v.online ? "on" : "off") + "\"><span class=\"orb\"></span><span>" + html_escape(loc.tr(v.online ? "tag.online" : "tag.offline")) + "</span></span>" +
                     (v.label == "reticle" ? "<span class=\"tag\">" + html_escape(loc.tr("tag.recommended")) + "</span>" : std::string()) + "<span class=\"vsize\">" +
                     html_escape(plural(loc, "vm.files", v.files, {human_size(v.bytes)})) + "</span></div></div></div>";   // (converted: files it makes)
            if (std::any_of(m.variants.begin(), m.variants.end(), [](const auto& v) { return v.label == "reticle_greyfix"; }))
                h += "<p>" + html_escape(loc.tr("variants.note.menu_textures")) + "</p>";
            return h + foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("primary", "vok", "modal", ico("down") + html_escape(loc.tr("vm.install"))));
        }
        case ModalKind::RestoreNew:
            return "<h3>" + html_escape(loc.tr("rpn.title")) + "</h3><p>" + html_escape(loc.tr("rpn.body")) + "</p><input type=\"text\" maxlength=\"40\" id=\"modal-input\" value=\"" + html_escape(m.input) + "\" data-nav=\"modal\"/>" +
                   foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("primary", "rpok", "modal", ico("flag") + html_escape(loc.tr("rpn.create"))));
        case ModalKind::NewGroup:
            return "<h3>" + html_escape(loc.tr("ng.title")) + "</h3><p>" + html_escape(loc.tr("ng.body")) + "</p><input type=\"text\" maxlength=\"40\" id=\"modal-input\" value=\"" + html_escape(m.input) + "\" data-nav=\"modal\"/>" +
                   foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("primary", "ngok", "modal", html_escape(loc.tr("ng.ok"))));
        case ModalKind::RestoreDelete: {
            const RestoreGroup g = restore_group(loc, s.restore, size_t(std::atoi(m.arg.c_str())), int64_t(std::time(nullptr)));
            if (g.first >= s.restore.size()) return {};
            const size_t n = g.last - g.first + 1;
            const std::string label = g.merge ? loc.tr("rp.merged.group") : restore_label(loc, s.restore[g.first]), when = when_text(loc, s.restore[g.first].created_unix, int64_t(std::time(nullptr)));
            return "<h3>" + html_escape(loc.tr(n > 1 ? "rpd.title.n" : "rpd.title", {std::to_string(n)})) + "</h3><p><b>" + html_escape(label) + "</b> · " + html_escape(when) + "</p><p>" + html_escape(loc.tr(n > 1 ? "rpd.body.n" : "rpd.body")) + "</p>" +
                   foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("danger", "rpdelok|" + m.arg, "modal", ico("trash") + html_escape(loc.tr(n > 1 ? "rpd.ok.n" : "rpd.ok"))));
        }
        case ModalKind::RestoreApply: {
            const size_t i = size_t(std::atoi(m.arg.c_str()));
            std::string h = "<h3>" + html_escape(loc.tr("rpa.title")) + "</h3>";
            if (i < s.restore.size()) h += "<p>" + html_escape(loc.tr("rpa.body", {restore_label(loc, s.restore[i])})) + "</p><div class=\"files modalfiles\">";
            for (const auto& d : s.diff) {
                if (is_merged_mod_name(d.name)) continue;   // made again from the mods, not restored
                const char cls = d.sign == '+' ? 'w' : d.sign == '-' ? 'l' : d.sign == '~' ? 'g' : 'm';
                const char* shown = d.sign == '+' ? "+" : d.sign == '-' ? "−" : d.sign == '~' ? "~" : "=";
                h += std::string("<div><span class=\"") + cls + "\">" + shown + "</span><span class=\"fp\">" + html_escape(display_name(loc, d.name)) + "</span><span class=\"muted\">" + html_escape(loc.tr(d.detail_key)) + "</span></div>";
            }
            h += "</div><p class=\"small muted\">" + html_escape(loc.tr("rpa.undo")) + "</p>";
            return h + foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("primary", "rpgook|" + m.arg, "modal", ico("undo") + html_escape(loc.tr("rp.go"))));
        }
        case ModalKind::DropReview: {
            size_t n = 0;
            for (const auto& it : m.drops) n += it.checked && it.status != "invalid";
            std::string h = "<h3>" + html_escape(loc.tr("drop.review.title")) + "</h3><p class=\"small\">" + html_escape(loc.tr("drop.review.trust")) + "</p><div class=\"dlist\">";
            for (size_t i = 0; i < m.drops.size(); ++i) {
                const DropItem& it = m.drops[i];
                const bool bad = it.status == "invalid";
                std::string status;
                if (it.status == "new") status = loc.tr("drop.st.new");
                else if (it.status == "update") status = loc.tr("drop.st.update", {it.detail.empty() ? loc.tr("drop.st.current") : it.detail});
                else if (it.status == "newer") status = loc.tr("drop.st.newer", {it.detail});
                else if (it.status == "same") status = loc.tr("drop.st.same", {it.detail});
                else if (it.status == "replace") status = loc.tr("drop.st.replace");
                else if (it.status == "choice") status = loc.tr("drop.st.choice", {std::to_string(it.variants)});
                else status = loc.tr("drop.st.invalid", {it.detail});
                const char* cls = bad ? "err" : (it.status == "new" || it.status == "update") ? "ok" : it.status == "newer" ? "warn" : "info";
                h += std::string("<div class=\"drow") + (bad ? " bad" : "") + "\"" + (bad ? "" : " data-act=\"dtog|" + std::to_string(i) + "\" data-nav=\"modal\"") + ">";
                h += std::string("<div class=\"switch") + (it.checked && !bad ? " on" : "") + (bad ? " locked" : "") + "\"><span class=\"knob\"></span></div>";
                h += "<div class=\"rinfo\"><div class=\"rname rn2\">" + html_escape(display_name(loc, it.name)) + (it.version.empty() ? "" : " <span class=\"muted small\">" + html_escape(version_text(it.version)) + "</span>") + "</div><div class=\"dst " + cls + "\">" + html_escape(status) + "</div></div></div>";
            }
            h += "</div>";
            return h + foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn(n ? "primary" : "disabled", "dropgo", "modal", ico("down") + html_escape(loc.tr("drop.review.go", {std::to_string(n)})), n == 0));
        }
        case ModalKind::UpdateCentre: {
            std::vector<const ModRow*> avail;
            std::vector<const UpdateRow*> stuck;
            for (const auto& mr : s.lib.mods)
                if (!mr.update.empty()) {
                    auto it = s.updates.find(mr.name);
                    if (it != s.updates.end() && (it->second.digest_missing || it->second.ignored)) stuck.push_back(&it->second);
                    else avail.push_back(&mr);
                }
            std::string h = "<h3>" + html_escape(loc.tr("uc.title")) + "</h3>";
            h += "<p class=\"small\">" + html_escape(s.updates_checking ? loc.tr("up.chk.busy") : s.updates_failed ? loc.tr("up.chk.fail") : avail.empty() && stuck.empty() ? loc.tr(s.updates_checked ? "uc.none" : "uc.unchecked") : plural(loc, "uc.count", avail.size() + stuck.size())) +
                 (s.updates_checking || s.updates_failed || s.updates_at.empty() ? std::string() : " <span class=\"okc nw\">" + html_escape(loc.tr("uc.at", {s.updates_at})) + "</span>") + "</p>";
            h += "<div class=\"actions upd\">" + btn(avail.empty() ? "big disabled" : "big primary", "updall", "modal", ico("down") + html_escape(loc.tr("updall")) + " (" + std::to_string(avail.size()) + ")", avail.empty()) +
                 btn(s.done_btn == "updcheck" ? "again done" : "again", "updcheck", "modal", ico(s.done_btn == "updcheck" ? "check" : "refresh") + html_escape(loc.tr(s.done_btn == "updcheck" ? "upd.done" : s.updates_checking ? "upd.checking" : s.updates_checked ? "upd.again" : "upd.check")), s.updates_checking) + "</div>";
            h += "<div class=\"dlist\">";
            for (const ModRow* mr : avail) {
                auto it = s.updates.find(mr->name);
                const bool open = s.upd_notes_open.count(mr->name) > 0;
                const std::string notes = it != s.updates.end() ? it->second.notes : std::string();
                h += "<div class=\"drow col\"><div class=\"drow1\"><div class=\"rinfo\"><div class=\"rname rn2\">" + html_escape(display_name(loc, mr->name)) + "</div><div class=\"dst ok\">" + html_escape(version_text(mr->version.empty() ? "?" : mr->version)) + " → " +
                     html_escape(version_text(mr->update)) + "</div></div>";
                if (!notes.empty()) h += btn("small ghost", "unotes|" + mr->name, "modal", html_escape(loc.tr(open ? "uc.hide" : "uc.show")));
                h += btn("small primary", "upd|" + mr->name, "modal", ico("down") + html_escape(loc.tr("ex.update"))) + "</div>";
                if (open) h += "<div class=\"dnotes\">" + html_escape(notes) + "</div>";
                h += "</div>";
            }
            h += "</div>";
            if (!stuck.empty()) {
                h += "<div class=\"sect\">" + html_escape_up(loc.tr("uc.stuck")) + "</div><div class=\"dlist\">";
                for (const UpdateRow* u : stuck)
                    h += "<div class=\"drow col\"><div class=\"rinfo\"><div class=\"rname rn2\">" + html_escape(display_name(loc, u->name)) + "</div><div class=\"dst warn\">" + html_escape(loc.tr(u->ignored ? "uc.ignored" : "uc.nodigest")) + "</div></div></div>";
                h += "</div>";
            }
            return h + foot(btn("sec", "close", "modal", html_escape(loc.tr("close"))));
        }
        case ModalKind::FolderPick: {
            std::string h = "<h3>" + html_escape(loc.tr("fp.title")) + "</h3><p class=\"small\">" + html_escape(loc.tr("fp.body")) + "</p><p class=\"small fp\"><b>" + html_escape(m.arg.empty() ? loc.tr("fp.drives") : m.arg) + "</b></p><div class=\"dlist\">";
            if (!m.arg.empty()) h += "<div class=\"drow\" data-act=\"fpup\" data-nav=\"modal\"><div class=\"rinfo\"><div class=\"rname rn2\">" + html_escape(loc.tr("fp.up")) + "</div></div></div>";
            for (size_t i = 0; i < m.names.size(); ++i)
                h += "<div class=\"drow\" data-act=\"fpopen|" + std::to_string(i) + "\" data-nav=\"modal\">" + ico("folder") + "<div class=\"rinfo\"><div class=\"rname rn2\">" + html_escape(m.names[i]) + "</div></div></div>";
            if (m.names.empty()) h += "<p class=\"muted small\">" + html_escape(loc.tr("fp.empty")) + "</p>";
            h += "</div><div class=\"sbtns\">" + btn("sec", "fpdialog", "modal", ico("folder") + html_escape(loc.tr("fp.dialog"))) + "</div>";
            return h + foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn(m.arg.empty() ? "disabled" : "primary", "fpuse", "modal", html_escape(loc.tr("fp.use")), m.arg.empty()));
        }
        case ModalKind::Help:
        case ModalKind::HelpMods: return help_modal_html(s, loc);
        case ModalKind::Language: {
            std::string h = "<h3>" + html_escape(loc.tr("lang.title")) + "</h3><p>" + html_escape(loc.tr("lang.body")) + "</p>";
            for (const auto& [code, name] : kLanguages)
                h += std::string("<div class=\"opt") + (s.lang == code ? " cur" : "") + "\" data-act=\"langset|" + code + "\" data-nav=\"modal\"><span class=\"rad\"></span><div><b>" + name + "</b></div></div>";
            return h + foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))));
        }
        case ModalKind::Quick: {   // Options / Start: every line has its own button, shown on it
            auto line = [&](Pr p, const char* act, const std::string& text, bool off = false) {
                const bool pad = s.prompt == "ps" || s.prompt == "xbox";
                return btn("qline", std::string("quick|") + act, "modal", (pad ? "<span class=\"qk\">" + glyph(s, p) + "</span>" : std::string()) + "<span class=\"ql\">" + html_escape(text) + "</span>", off);
            };
            bool any_on = false;
            for (const auto& r : s.lib.mods) any_on = any_on || (r.on && !r.made_by_manager);
            return "<h3>" + html_escape(loc.tr("quick.title")) + "</h3><div class=\"qlist\">" + line(Pr::Start, "playok", loc.tr("quick.play"), !can_play(s)) + line(Pr::Context, "help", loc.tr("help.title")) + line(Pr::Toggle, "coopshare", loc.tr("coop.btn"), !any_on) +
                   line(Pr::Fog, "fogtog", loc.tr(s.reduce_motion ? "fog.foot.os" : s.fog_paused ? "quick.fog.on" : "quick.fog.off"), s.reduce_motion) + line(Pr::TabNext, "openmods", loc.tr("foot.openmods")) +
                   line(Pr::TabPrev, "langs", loc.tr("lang.title")) +
                   line(Pr::PagePrev, "updgame", game_update_available(s) ? loc.tr("up.game.btn", {s.upd.rel.game_version}) : loc.tr("quick.chk.game")) +
                   line(Pr::Select, "updmm", manager_update_available(s) ? loc.tr("up.mm.btn", {s.upd.rel.manager_version}) : loc.tr("quick.chk.mm")) + line(Pr::PageNext, "about", loc.tr("about")) + "</div>";
        }
        case ModalKind::PcPick: {
            size_t n = 0;
            for (const auto& it : m.drops) n += it.checked;
            std::string h = "<h3>" + html_escape(loc.tr("pc.title")) + "</h3><p class=\"small\"><b>" + html_escape(loc.tr("pc.accepts")) + "</b></p><p class=\"small\">" + html_escape(loc.tr("drop.review")) + "</p>";
            h += "<div class=\"sect\">" + html_escape_up(loc.tr("pc.recent")) + " <span class=\"muted small\">" + html_escape(m.arg) + "</span></div><div class=\"dlist\">";
            if (m.drops.empty()) h += "<p class=\"muted small\">" + html_escape(loc.tr("pc.none")) + "</p>";
            for (size_t i = 0; i < m.drops.size(); ++i) {
                const DropItem& it = m.drops[i];
                h += "<div class=\"drow\" data-act=\"dtog|" + std::to_string(i) + "\" data-nav=\"modal\"><div class=\"switch" + std::string(it.checked ? " on" : "") + "\"><span class=\"knob\"></span></div><div class=\"rinfo\"><div class=\"rname rn2\">" +
                     html_escape(it.name) + "</div><div class=\"dst info\">" + html_escape(it.detail) + "</div></div></div>";
            }
            h += "</div><div class=\"sbtns\">" + btn("sec", "instfile", "modal", "<span class=\"bkey\">" + (s.prompt == "ps" || s.prompt == "xbox" ? glyph(s, Pr::Toggle) : kc("Ctrl+O")) + "</span>" + ico("folder") + html_escape(loc.tr("pc.other"))) + "</div>";
            return h + foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn(n ? "primary" : "disabled", "pcgo", "modal", ico("down") + html_escape(loc.tr("pc.go", {std::to_string(n)})), n == 0));
        }
        case ModalKind::Report:
            if (!m.arg.empty()) {   // saved: the file is already in Downloads
                return report_crumbs_html(s, loc) + "<h3>" + html_escape(loc.tr("rep.saved.title")) + "</h3><div class=\"state\">" + ico("check") + "<span>" + html_escape(loc.tr(m.note == "elsewhere" ? "rep.saved.other" : "rep.saved")) + "</span></div><p class=\"small fp\">" + html_escape(m.arg) + "</p><p class=\"small\">" +
                       html_escape(loc.tr("rep.issue.how")) + "</p><div class=\"sbtns fit3\">" + btn("small sec", "repshow", "modal", ico("folder") + html_escape(loc.tr("rep.show"))) + btn("small sec", "repcopy", "modal", ico("copy") + html_escape(loc.tr("rep.copy"))) +
                       btn("small sec", "repother", "modal", ico("save") + html_escape(loc.tr("rep.other"))) + "</div>" + report_mods_html(s, loc, false) +
                       foot(btn("ghost", "close", "modal", html_escape(loc.tr("close"))) + btn("primary", "repissue", "modal", ico("globe") + html_escape(loc.tr("rep.issue"))));
            }
            return report_crumbs_html(s, loc) + "<h3>" + html_escape(loc.tr("rep.title")) + "</h3>" + (m.install_name.empty() ? std::string() : "<p><b>" + html_escape(loc.tr("rep.about", {display_name(loc, m.install_name)})) + "</b></p>") + "<p>" + html_escape(loc.tr("rep.body")) + "</p><ul><li>\xE2\x80\xA2 " + html_escape(loc.tr("rep.l1")) + "</li><li>\xE2\x80\xA2 " + html_escape(loc.tr("rep.l2")) + "</li><li>\xE2\x80\xA2 " + html_escape(loc.tr("rep.l3")) + "</li></ul><p class=\"small muted\">" +
                   html_escape(loc.tr("rep.note")) + "</p>" + report_mods_html(s, loc, true) + foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("primary", "reportok", "modal", ico("save") + html_escape(loc.tr("rep.save"))));
        case ModalKind::About:
            return brand_logo(s, " big") + "<p>" + html_escape(loc.tr("about.body", {s.upd.current.empty() ? std::string(DESMM_VERSION) : s.upd.current})) + "</p><p class=\"small\">" + html_escape(loc.tr("about.fan")) + "</p><p class=\"small muted\">" + html_escape(loc.tr("about.ai")) + "</p><p class=\"small muted\">" + html_escape(loc.tr("about.credits")) + "</p>" +
                   "<div class=\"optrow\"><span class=\"switch" + std::string(!s.fog_paused && !s.reduce_motion ? " on" : "") + (s.reduce_motion ? " locked" : "") + "\"" + (s.reduce_motion ? "" : " data-act=\"fogtog\" data-nav=\"modal\"") +
                   "><span class=\"knob\"></span></span><div class=\"grow\"><b>" + html_escape(loc.tr("fog.title")) + "</b><div class=\"small muted\">" + html_escape(loc.tr(s.reduce_motion ? "fog.os" : "fog.hint")) + "</div></div></div>" +
                   "<div class=\"optrow\"><span class=\"switch" + std::string(s.play_ask ? " on" : "") + "\" data-act=\"playask\" data-nav=\"modal\"><span class=\"knob\"></span></span><div class=\"grow\"><b>" + html_escape(loc.tr("play.ask.title")) + "</b><div class=\"small muted\">" + html_escape(loc.tr("play.ask.hint")) + "</div></div></div>" +
                   foot(btn("ghost", "licenses", "modal", html_escape(loc.tr("about.licenses"))) + btn("primary", "close", "modal", html_escape(loc.tr("close"))));
        case ModalKind::Licenses:
            return "<h3>" + html_escape(loc.tr("lic.title")) + "</h3><p class=\"small muted\">" + html_escape(loc.tr("lic.intro")) + "</p><div class=\"lic\">" + html_escape(m.arg) + "</div>" +
                   foot(btn("primary", "close", "modal", html_escape(loc.tr("close"))));
        case ModalKind::Error: {
            std::string title = m.error_title_key.empty() ? loc.tr("err.title") : loc.tr(m.error_title_key);
            if (!m.error_mod.empty()) title = loc.tr("err.title.mod", {m.error_mod});   // which mod it is about
            std::string body;
            body = "<p>" + html_escape(error_text(loc, m.error)) + file_fate(loc, m.error_file) + "</p>";
            body += "<p class=\"small muted\">" + html_escape(loc.tr("err.next")) + "</p>";
            if (!m.error.message.empty() && m.error.code != 80 && m.error.code != 83 && m.error.code != 84 && s.lang.compare(0, 2, "en") != 0) body += "<p class=\"small muted\">" + html_escape(loc.tr("err.code", {std::to_string(m.error.code)})) + "</p>";   // the core's sentence is English
            else if (!m.error.message.empty() && m.error.code != 80 && m.error.code != 83 && m.error.code != 84) body += "<p class=\"small muted\">" + html_escape(loc.tr("err.details", {std::to_string(m.error.code), m.error.message})) + "</p>";
            const bool rnd = detail::item_randomizer(m.error_mod.empty() ? m.error.subject : m.error_mod);
            if (rnd) body += notice("info", ico("shuffle"), html_escape(loc.tr("fail.rnd")));
            std::string buttons = btn("ghost", "close", "modal", html_escape(loc.tr("close")));
            if (m.error_file == "kept" || m.error_file == "ask")
                buttons = btn("sec", "errdel", "modal", ico("trash") + html_escape(loc.tr("fail.file.delete"))) + btn("sec", "errkeep", "modal", ico("x") + html_escape(loc.tr("fail.file.keep")));
            if (rnd) buttons += btn("primary", "errrnd", "modal", ico("shuffle") + html_escape(loc.tr("fail.rnd.go")));
            // the next step, as a button, from the cause (BUG-005): wait, try again, or go to the page
            int status = 0;
            if (m.error.code == 42) {
                const size_t at = m.error.message.rfind("error ");
                status = at == std::string::npos ? 0 : std::atoi(m.error.message.c_str() + at + 6);
            }
            const bool nexus_row = !m.error_row.empty() && m.error_row.compare(0, 6, "nexus-") == 0;
            const bool denied = status == 403 || status == 401 || m.error.code == 50;
            const bool gone = status == 404 || status == 410;
            const bool wait = status == 429 || m.error.code == 51;
            const bool again = m.error.code == 5 || m.error.code == 40 || m.error.code == 41 || m.error.code == 43 || m.error.code == 44 || m.error.code == 45 || m.error.code == 52 ||
                               (m.error.code == 42 && !denied && !gone && !wait);
            std::string first;
            if (nexus_row && denied) first = btn("primary", "nxpage|" + m.error_row, "modal", ico("globe") + html_escape(loc.tr("nx.file.site")));
            else if (nexus_row && gone) first = btn("primary", "nxpage|" + m.error_row, "modal", ico("globe") + html_escape(loc.tr("nx.open_on")));
            else if (again) first = btn("primary", m.error_retry.empty() ? "retry" : "modalretry", "modal", ico("refresh") + html_escape(loc.tr("tryagain")));
            buttons += first;
            for (const auto& link : m.error_related)
                if (link.compare(0, 8, "https://") == 0 && first.find("nxpage") == std::string::npos) {
                    buttons += btn("sec", "modalurl", "modal", ico("globe") + html_escape(loc.tr("err.open_page")));
                    break;
                }
            buttons += btn("sec", "reportfromerr", "modal", html_escape(loc.tr("err.report")));
            return "<h3>" + html_escape(title) + "</h3>" + body + foot(buttons);
        }
    }
    return {};
}

}  // namespace

/// The dialog's text scrolls on its own and the button bar stays in view (a long dialog on a small window kept its buttons below the edge).
std::string view_modal(const AppState& s, const Localizer& loc) {
    const std::string h = modal_body(s, loc);
    const size_t at = h.rfind("<div class=\"mb\">");
    if (h.empty() || at == std::string::npos) return h;
    return "<div class=\"mscroll\">" + h.substr(0, at) + "</div>" + h.substr(at);
}

}  // namespace desmm::ui
