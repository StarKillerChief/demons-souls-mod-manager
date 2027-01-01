// SPDX-License-Identifier: MIT
// The Explore tab (cards, filters, the side panel with the variation picker), the Collections tab and the modals that
// belong to them. Every visible text goes through the Localizer.
#include "ui/views_catalog.hpp"
#include "ui/views_requirements.hpp"
#include "ui/views_updates.hpp"

#include <algorithm>
#include <ctime>
#include <cstdio>
#include <set>

#include "desmm/media.hpp"
#include "desmm/catalog.hpp"   // fold_text only: the same accent-blind search as the core
#include "desmm/merge.hpp"     // kMergedModName
#include "ui/compat_ui.hpp"
#include "ui/views.hpp"
#include "ui/views_detail.hpp"

namespace desmm::ui {

namespace {
std::string source_label_of(const Localizer& loc, const std::string& src);   // defined below
}  // namespace

using namespace detail;

// --- helpers --------------------------------------------------------------------------------------------------------

std::string pick_text(const std::string& both, const std::string& lang) {
    const size_t tab = both.find('\t');
    if (tab == std::string::npos) return both;
    const bool pt = lang.compare(0, 2, "pt") == 0;
    return pt ? both.substr(0, tab) : both.substr(tab + 1);
}

std::string format_count(uint64_t n, const std::string& lang) {
    std::string digits = std::to_string(n), out;
    const char sep = lang.compare(0, 2, "pt") == 0 ? '.' : ',';
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) out.push_back(sep);
        out.push_back(digits[i]);
    }
    return out;
}

const CatalogRow* find_catalog_row(const ExploreState& ex, const std::string& id) {
    for (const auto& r : ex.view.rows)
        if (r.id == id) return &r;
    for (const auto& r : ex.nexus_rows)
        if (r.id == id) return &r;
    for (const auto& r : ex.page_rows)   // pages opened from the Library: not part of the Explore grid
        if (r.id == id) return &r;
    for (const auto& r : ex.fav_rows)
        if (r.id == id && r.from_nexus()) return &r;
    return nullptr;
}

// --- favorites ------------------------------------------------------------------------------------------------------

bool is_favorite(const ExploreState& ex, const std::string& id) {
    return !id.empty() && std::any_of(ex.fav_rows.begin(), ex.fav_rows.end(), [&](const CatalogRow& r) { return r.id == id; });
}

std::string favorite_button(const AppState& s, const Localizer& loc, const std::string& id, bool alone) {
    const bool on = is_favorite(s.ex, id);
    return btn(std::string("small sec favb") + (on ? " on" : "") + (alone ? " wide" : ""), "fav|" + id, "side", ico(on ? "mark_on" : "mark") + (alone ? html_escape(loc.tr(on ? "fav.is" : "fav.do")) : std::string()));
}

std::string favorite_line(const CatalogRow& r) {
    std::string text = pick_text(r.description, "pt-BR");
    if (text.size() > 600) {
        size_t cut = 600;
        while (cut > 0 && (uint8_t(text[cut]) & 0xC0) == 0x80) --cut;   // never in the middle of a letter
        text.resize(cut);
    }
    std::string line;
    for (std::string f : {r.id, r.name, r.author, r.category, r.online, r.thumb_url, r.created, r.updated, std::to_string(r.downloads), std::to_string(r.size), std::to_string(r.swatch), text}) {
        for (char& c : f)
            if (uint8_t(c) < 0x20) c = ' ';
        line += (line.empty() ? "" : "\t") + f;
    }
    return line;
}

CatalogRow favorite_from_line(const std::string& line) {
    std::vector<std::string> f(1);
    for (char c : line)
        if (c == '\t') f.emplace_back();
        else f.back() += c;
    CatalogRow r;
    if (f.size() < 12 || f[0].empty() || f[1].empty()) return r;
    r.id = f[0], r.name = f[1], r.author = f[2], r.category = f[3], r.online = f[4], r.thumb_url = f[5], r.created = f[6], r.updated = f[7];
    r.downloads = std::strtoull(f[8].c_str(), nullptr, 10), r.size = std::strtoull(f[9].c_str(), nullptr, 10), r.swatch = uint32_t(std::strtoul(f[10].c_str(), nullptr, 10));
    r.description = f[11];
    if (r.id.compare(0, 6, "nexus-") == 0) {
        r.nexus_mod_id = std::atoll(r.id.c_str() + 6);
        r.kind = "nexus", r.source = "Nexus", r.installable = true;
        r.page_url = "https://www.nexusmods.com/demonssouls/mods/" + std::to_string(r.nexus_mod_id);
    }
    return r;
}

InstallRoute install_route(const CatalogRow& r) { return r.from_nexus() ? InstallRoute::NexusPage : InstallRoute::Catalog; }

const CatalogRow* github_twin(const ExploreState& ex, const CatalogRow& r) {
    if (!r.from_nexus()) return nullptr;
    for (const auto& c : ex.view.rows)
        if (c.certified && !c.hidden && c.same_as_nexus == r.nexus_mod_id && c.installable && c.kind != "nexus") return &c;   // only our own list may take the place of a Nexus page
    return nullptr;
}

bool install_needs_sign_in(const CatalogRow& r, bool signed_in) { return !signed_in && (r.from_nexus() || r.kind == "nexus"); }

CatalogRow* find_row(ExploreState& ex, const std::string& id) {
    for (auto& r : ex.nexus_rows)
        if (r.id == id) return &r;
    for (auto& r : ex.page_rows)
        if (r.id == id) return &r;
    for (auto& r : ex.view.rows)   // a catalog entry with a picture of its own
        if (r.id == id) return &r;
    for (auto& r : ex.fav_rows)
        if (r.id == id && r.from_nexus()) return &r;
    return nullptr;
}

const ModRow* installed_row_of(const AppState& s, const CatalogRow& row) {
    for (const auto& m : s.lib.mods)
        if (!m.catalog.empty() && m.catalog == row.id && m.extra.empty()) return &m;
    for (const auto& m : s.lib.mods)
        if (m.name == row.folder_name && m.extra.empty()) return &m;
    if (const CatalogRow* twin = github_twin(s.ex, row)) return installed_row_of(s, *twin);
    return nullptr;
}

std::string platform_of(const CatalogRow& r) {
    const CompatInfo& c = compat_of_row(r);
    return c.ps5 ? "ps5" : c.ps5_maybe ? "maybe" : "ps3";
}

std::string format_date(const std::string& iso, const std::string& lang) {
    if (iso.size() < 10 || iso[4] != '-' || iso[7] != '-') return {};
    if (lang.compare(0, 2, "pt") == 0) return iso.substr(8, 2) + "/" + iso.substr(5, 2) + "/" + iso.substr(0, 4);
    return iso.substr(0, 10);
}

std::string format_date_unix(int64_t t, const std::string& lang) {
    const std::time_t tt = std::time_t(t);
    std::tm tmv{};
#ifdef _WIN32
    gmtime_s(&tmv, &tt);
#else
    gmtime_r(&tt, &tmv);
#endif
    char b[16];
    std::strftime(b, sizeof b, "%Y-%m-%d", &tmv);
    return format_date(b, lang);
}

const ModRow* installed_file_row(const AppState& s, const CatalogRow& row, const CatalogVariantRow& v) {
    if (v.file_id <= 0) return nullptr;
    for (const auto& m : s.lib.mods)
        if (m.catalog == row.id && m.nexus_file_id == v.file_id) return &m;
    return nullptr;
}

/// The one installed mod a page stands for: the one with an update first (its new file is another file, so no row of the page is installed),
/// else the only one. Several files installed: none, each file's row says its own state.
const ModRow* panel_mod_of(const AppState& s, const CatalogRow& c) {
    const ModRow* only = installed_row_of(s, c);
    size_t n = 0;
    for (const auto& m : s.lib.mods)
        if (!m.catalog.empty() && m.catalog == c.id) {
            if (!m.update.empty()) return &m;
            ++n;
            if (!only) only = &m;
        }
    return n > 1 && (!only || only->update.empty()) ? nullptr : only;
}

size_t installed_files(const AppState& s, const CatalogRow& row) {
    size_t n = 0;
    for (const auto& m : s.lib.mods)
        if (!m.catalog.empty() && m.catalog == row.id) ++n;
    if (!n && installed_row_of(s, row)) n = 1;
    return n;
}

namespace {

const Job* catalog_job(const AppState& s, const std::string& id) {
    for (const auto& j : s.jobs)
        if ((j.kind == "catalog") && (j.key == id || j.key.compare(0, id.size() + 1, id + "|") == 0)) return &j;
    return nullptr;
}

const Job* file_job(const AppState& s, const std::string& id, const std::string& vid) {
    for (const auto& j : s.jobs)
        if (j.kind == "catalog" && j.key == id + "|" + vid) return &j;
    return nullptr;
}

std::string category_label(const Localizer& loc, const std::string& c) {
    const std::string key = "cat." + c;
    if (loc.has(key)) return loc.tr(key);
    if (c.empty()) return c;
    return upper_utf8(c.substr(0, 1)) + c.substr(1);
}

const char* category_icon(const std::string& c) { return c == "language" ? "lang" : c == "visual" ? "eye" : c == "fixes" ? "wrench" : c == "gameplay" ? "gamepad" : "dots"; }

std::string size_text(uint64_t bytes) { return bytes ? human_size(bytes) : std::string(); }

// the chosen main variation of an entry: the player's pick, else the author's recommendation, else the first
const CatalogVariantRow* chosen_variant(const ExploreState& ex, const CatalogRow& r) {
    const CatalogVariantRow *first = nullptr, *rec = nullptr;
    auto it = ex.pick.find(r.id);
    for (const auto& v : r.variants) {
        if (v.optional) continue;
        if (it != ex.pick.end() && v.id == it->second) return &v;
        if (v.unsupported) continue;   // a .7z / .rar is never the default
        if (!first) first = &v;
        if (v.recommended && !rec) rec = &v;
    }
    if (!first && !rec)   // only files that cannot be opened: show the first, the side panel says why it cannot be installed
        for (const auto& v : r.variants)
            if (!v.optional) return &v;
    return rec ? rec : first;
}

size_t main_variants(const CatalogRow& r) {
    return size_t(std::count_if(r.variants.begin(), r.variants.end(), [](const CatalogVariantRow& v) { return !v.optional; }));
}
size_t extra_variants(const CatalogRow& r) { return r.variants.size() - main_variants(r); }

std::string option_choice(const ExploreState& ex, const CatalogRow& r, const GenOptionRow& o) {
    auto it = ex.options.find(r.id);
    if (it != ex.options.end()) {
        auto jt = it->second.find(o.id);
        if (jt != it->second.end() && std::find(o.choices.begin(), o.choices.end(), jt->second) != o.choices.end()) return jt->second;
    }
    return o.default_choice;
}

std::string online_text(const Localizer& loc, const std::string& online) {
    if (online == "look") return "<span class=\"okc\">" + html_escape(loc.tr("ex.online.yes")) + "</span>";
    if (online == "gameplay") return "<span class=\"warnc\">" + html_escape(loc.tr("ex.online.no")) + "</span>";
    return "<span class=\"muted\">" + html_escape(loc.tr("ex.online.unknown")) + "</span>";
}

// 0 downloading, 1 checking, 2 installing / building
int phase_of(const Job& j) {
    if (j.step == "download" || j.step == "resolve" || j.step.empty()) return 0;
    if (j.step == "verify") return 1;
    return 2;
}

std::string phases_html(const Localizer& loc, const Job& j, bool generated) {
    const int cur = phase_of(j);
    const char* names[4] = {"ex.phase.download", "ex.phase.verify", generated ? "ex.phase.generate" : "ex.phase.install", "ex.phase.done"};
    std::string h = "<div class=\"steps\">";
    for (int i = 0; i < 4; ++i) h += std::string("<span class=\"") + (i < cur ? "d" : i == cur ? "c" : "") + "\">" + (i < cur ? ico("check") + " " : std::string()) + html_escape(loc.tr(names[i])) + "</span>";
    return h + "</div>";
}

// Dusklight's install button as a state machine: while a job runs the button itself is the progress (label + bar), with the
// steps under it; Install -> Downloading -> Checking -> Installing -> Installed, and a failure becomes "Try again" + the reason.
std::string install_progress_html(const AppState& s, const Localizer& loc, const Job& j, bool generated) {
    (void)s;
    const int p = job_percent(j);
    std::string h = "<div class=\"inst\"><div class=\"ibtn run\" data-hint=\"" + html_escape(loc.tr("hint.inst.run")) + "\"><div class=\"fill\" style=\"width:" + std::to_string(p) +
                    "%\"></div><span class=\"il\">" + html_escape(upper_utf8(step_text(loc, j))) + "</span><span class=\"ip\">" + std::to_string(p) + "%</span></div>";
    h += phases_html(loc, j, generated);
    h += "<div class=\"sbtns tight\">" + btn("small ghost", "cancel|" + std::to_string(j.id), "side", html_escape(loc.tr("cancel"))) + "</div></div>";
    return h;
}

// "Installed" is a button too: under the ring or the mouse it says what pressing it does, and asks before doing it.
std::string installed_button(const Localizer& loc, const ModRow& inst, const std::string& cls) {
    return "<button class=\"" + cls + " instb\" data-act=\"rm|" + html_escape(inst.name) + "\" data-nav=\"side\"><span class=\"i1\"><span class=\"il\">" + html_escape(upper_utf8(loc.tr("ex.installed"))) + "</span>" + ico("check") +
           "</span><span class=\"i2\">" + ico("trash") + "<span class=\"il\">" + html_escape(upper_utf8(loc.tr("uninstall"))) + "</span></span></button>";
}

/// Right under "Installed": on to the mod in the Library.
std::string see_in_library(const Localizer& loc, const ModRow& inst, const std::string& cls) { return btn(cls + " seelib", "viewlib|" + inst.name, "side", ico("folder") + html_escape(loc.tr("ex.see_lib"))); }

const Job* update_job(const AppState& s, const std::string& mod) {
    for (const auto& j : s.jobs)
        if (j.kind == "update" && j.mod == mod) return &j;
    return nullptr;
}

std::string update_button(const Localizer& loc, const ModRow& inst, const std::string& cls) { return btn(cls, "upd|" + inst.name, "side", ico("update") + html_escape(loc.tr("upd.to", {inst.update}))); }

/// The mod is here: "Installed", or "Update to ..." while there is a newer version, with the bookmark on the same line.
std::string install_done_html(const AppState& s, const Localizer& loc, const CatalogRow& c, const ModRow& inst, bool head) {
    if (const Job* j = update_job(s, inst.name)) return install_progress_html(s, loc, *j, false);
    std::string h = "<div class=\"inst\"><div class=\"instrow\">" + (inst.update.empty() ? installed_button(loc, inst, "ibtn done") : update_button(loc, inst, "primary")) + (head ? favorite_button(s, loc, c.id, false) : std::string()) + "</div>" +
                    (head ? see_in_library(loc, inst, "sec") : std::string());
    h += "<div class=\"icap\">" + html_escape(loc.tr(inst.on ? "ex.installed_on" : "ex.installed_off")) + "</div></div>";
    return h;
}

std::string install_failed_html(const AppState& s, const Localizer& loc, const CatalogRow& c, const std::string& retry_html) {
    auto it = s.ex.failed.find(c.id);
    if (it == s.ex.failed.end()) return {};
    return "<div class=\"inst\">" + retry_html + "<div class=\"icap err\"><b>" + html_escape(loc.tr("ex.failed2")) + "</b> " + html_escape(it->second) + "</div></div>";
}

}  // namespace

const CatalogVariantRow* selected_variant(const ExploreState& ex, const CatalogRow& r) { return chosen_variant(ex, r); }

std::vector<const CatalogRow*> visible_catalog_rows(const AppState& s) {
    const ExploreState& ex = s.ex;
    std::vector<std::string> words;
    {
        const std::string folded = fold_text(ex.q);
        size_t i = 0;
        while (i < folded.size()) {
            while (i < folded.size() && folded[i] == ' ') ++i;
            size_t j = i;
            while (j < folded.size() && folded[j] != ' ') ++j;
            if (j > i) words.push_back(folded.substr(i, j - i));
            i = j;
        }
    }
    std::vector<const CatalogRow*> out, pool;
    for (const auto& r : ex.view.rows) pool.push_back(&r);
    // One card per Nexus mod: a catalog entry that points at a Nexus mod and the Nexus search both list it. Matched by the Nexus mod id
    // (never by title); the catalog entry wins because it carries the catalog's own data and installs through the same Nexus route.
    auto nexus_id_of = [](const CatalogRow& r) -> int64_t {
        if (r.nexus_mod_id > 0) return r.nexus_mod_id;
        return r.id.compare(0, 6, "nexus-") == 0 ? std::atoll(r.id.c_str() + 6) : 0;
    };
    std::set<int64_t> listed;
    for (const auto& r : ex.view.rows)
        if (int64_t n = nexus_id_of(r)) listed.insert(n);
    for (const auto& r : ex.nexus_rows)
        if (!listed.count(nexus_id_of(r))) pool.push_back(&r);
    const bool favs = ex.category == "fav";
    if (favs)   // the favorites that no search brought: a Nexus mod is kept whole, a mod of the catalogue comes from the catalogue
        for (const auto& r : ex.fav_rows)
            if (r.from_nexus() && !listed.count(r.nexus_mod_id) && std::none_of(ex.nexus_rows.begin(), ex.nexus_rows.end(), [&](const CatalogRow& x) { return x.id == r.id; })) pool.push_back(&r);
    for (const CatalogRow* rp : pool) {
        const CatalogRow& r = *rp;
        if (r.hidden) continue;
        if (favs && !is_favorite(ex, r.id)) continue;
        if (!favs && ex.ps3_only && compat_of_row(r).ps5) continue;   // a favorite was chosen by the player: nothing hides it
        if (!favs && ex.hide_programs && compat_of_row(r).needs_program) continue;
        if (!favs && !ex.category.empty() && r.category != ex.category) continue;
        if (!ex.source.empty()) {
            const std::string kind = r.kind == "generated" ? "github" : r.kind;
            if (kind != ex.source) continue;
        }
        if (!words.empty()) {
            const std::string hay = fold_text(r.name + " " + r.author + " " + r.id + " " + r.category + " " + pick_text(r.description, s.lang) + " " + pick_text(r.description, "en"));
            bool all = true;
            for (const auto& w : words)
                if (hay.find(w) == std::string::npos) all = false;
            if (!all) continue;
        }
        out.push_back(&r);
    }
    auto by_name = [](const CatalogRow* a, const CatalogRow* b) { return fold_text(a->name) < fold_text(b->name); };
    if (ex.sort == "name") {
        std::stable_sort(out.begin(), out.end(), by_name);
    } else if (ex.sort == "recent" || ex.sort == "updated") {
        const bool recent = ex.sort == "recent";
        std::stable_sort(out.begin(), out.end(), [&](const CatalogRow* a, const CatalogRow* b) {
            const std::string& x = recent && !a->created.empty() ? a->created : a->updated;
            const std::string& y = recent && !b->created.empty() ? b->created : b->updated;
            if (x != y) return x > y;
            return by_name(a, b);
        });
    } else {
        std::stable_sort(out.begin(), out.end(), [&](const CatalogRow* a, const CatalogRow* b) {
            if (a->downloads != b->downloads) return a->downloads > b->downloads;
            return by_name(a, b);
        });
        // an entry the catalog highlights (it carries a badge, like "Optional") leads the default order
        if (words.empty()) std::stable_partition(out.begin(), out.end(), [](const CatalogRow* r) { return !r->badge.empty(); });
    }
    return out;
}

// --- the cards ------------------------------------------------------------------------------------------------------

namespace {

// the flat colour, and the mod's picture over it when one was downloaded (the window loads it by its cached name)
std::string pic_style(const AppState& s, const CatalogRow& c) {
    std::string st = "background-color:" + hex6(c.swatch);
    const std::string& name = !c.thumb.empty() ? c.thumb : (s.thumb_index.count(c.id) ? s.thumb_index.at(c.id) : std::string());
    if (!name.empty()) st += ";decorator:image(nxthumb-" + html_escape(name) + " cover center center)";
    return st;
}

/// Another program of this kind on Nexus, not a mod: there is nothing to put in the mods folder.
bool is_other_manager(const CatalogRow& c) { return c.nexus_mod_id == 174; }

std::string card_html(const AppState& s, const Localizer& loc, const CatalogRow& c) {
    const Job* job = catalog_job(s, c.id);
    const size_t n_inst = installed_files(s, c);
    const bool nexus = c.nexus_mod_id > 0;
    const CompatInfo& cp = compat_of_row(c);
    const std::string plat = platform_of(c);
    std::string foot;
    if (job) {
        foot = "<div class=\"bar\"><i style=\"width:" + std::to_string(job_percent(*job)) + "%\"></i></div><span class=\"muted small pct\">" + std::to_string(job_percent(*job)) + "%</span>";
    } else if (c.soon) {
        foot = "<span class=\"muted small\">" + html_escape(loc.tr("soon")) + "</span>";
    } else if (n_inst > 0) {
        const bool several = nexus && c.detail_loaded && main_variants(c) + extra_variants(c) > 1;
        foot = "<span class=\"state\">" + ico("check") + "<span>" + html_escape(several ? loc.tr("ex.n_installed", {std::to_string(n_inst)}) : loc.tr("ex.installed")) + "</span></span>";
        if (const ModRow* im = panel_mod_of(s, c); im && !im->update.empty()) foot += btn("small", "upd|" + im->name, "cards", html_escape(loc.tr("ex.update")));
    } else if (is_other_manager(c)) {
        foot = "<span class=\"tag cf\">" + html_escape(loc.tr("ex.other_manager.tag")) + "</span>";
    } else if (cp.pre_block) {
        foot = "<span class=\"tag cf\">" + html_escape(loc.tr(cp.needs_program ? "ex.needs_program" : "compat.tag.block")) + "</span>";
    } else {
        std::string meta = size_text(c.size);
        if (c.downloads) meta += std::string(meta.empty() ? "" : " · ") + format_count(c.downloads, s.lang) + "↓";
        foot = "<span class=\"muted small\">" + html_escape(meta) + "</span>";
        if (!c.installable) foot += btn("small disabled", "", "cards", html_escape(loc.tr("soon")), true);
        else if (!nexus) foot += btn("small sec", "cinst|" + c.id, "cards", html_escape(loc.tr("ex.install")));
    }
    std::string badges = "<span class=\"src\">" + html_escape(source_label_of(loc, c.source)) + "</span>";
    const std::string badge = pick_text(c.badge, s.lang);
    if (fully_covered(s, c)) badges += "<span class=\"feat sb\">" + html_escape(loc.tr("sb.badge")) + "</span>";
    else if (!badge.empty()) badges += "<span class=\"feat\">" + html_escape(badge) + "</span>";
    if (nexus && adapts_on_install(c.nexus_mod_id)) badges += "<span class=\"feat\">" + html_escape(loc.tr("tag.adapted")) + "</span>";
    if (plat == "maybe") badges += "<span class=\"feat vb\">" + html_escape(loc.tr("ex.maybe_ps5")) + "</span>";
    else if (plat == "ps5") badges += "<span class=\"feat vb\">" + html_escape(loc.tr("ex.ps5")) + "</span>";
    else if (main_variants(c) > 1 && !nexus) badges += "<span class=\"feat vb\">" + html_escape(loc.tr("ex.variants_n", {std::to_string(main_variants(c))})) + "</span>";
    std::string ca = html_escape(c.author) + " · " + html_escape(category_label(loc, c.category));
    const bool by_new = s.ex.sort == "recent" && !c.created.empty();
    const std::string when = format_date(by_new ? c.created : (c.updated.empty() ? c.created : c.updated), s.lang);
    if (!when.empty()) ca += " · " + html_escape(loc.tr(by_new ? "ex.published" : "ex.updated_on", {when}));
    // the online state on its own line, orb and words together, never broken in the middle of the author line
    std::string net;
    if (c.online == "look" || c.online == "gameplay") {
        const bool look = c.online == "look";
        net = std::string("<div class=\"cstat\"><span class=\"net ") + (look ? "on" : "off") + "\"><span class=\"orb\"></span><span>" + html_escape(loc.tr(look ? "ex.online.short" : "ex.offline.short")) + "</span></span></div>";
    }
    return std::string("<div class=\"card") + (s.ex.sel == c.id ? " sel" : "") + "\" data-act=\"bsel|" + html_escape(c.id) + "\" data-nav=\"cards\" data-key=\"card|" + html_escape(c.id) + "\">" +
           "<div class=\"img\" style=\"" + pic_style(s, c) + "\">" + badges + "</div><span class=\"cfav" + std::string(is_favorite(s.ex, c.id) ? " on" : "") + "\" data-act=\"fav|" + html_escape(c.id) + "\" data-hint=\"" + html_escape(loc.tr(is_favorite(s.ex, c.id) ? "fav.remove" : "fav.add")) + "\">" +
           ico(is_favorite(s.ex, c.id) ? "mark_on" : "mark") + "</span><div class=\"cb\"><div class=\"cn\">" + html_escape(display_name(loc, c.name)) + "</div><div class=\"ca\">" + ca + "</div>" + net + "<div class=\"cd\">" +
           html_escape(pick_text(c.description, s.lang)) + "</div><div class=\"cf\">" + foot + "</div></div></div>";
}

}  // namespace

std::string explore_grid_html(const AppState& s, const Localizer& loc) {
    const ExploreState& ex = s.ex;
    const bool nexus_wanted = ex.source != "github";
    if (!ex.loaded && ex.category != "fav" && !(nexus_wanted && !ex.nexus_rows.empty())) {
        if (ex.loading || ex.nexus_loading) return "<p class=\"muted exmsg\">" + html_escape(loc.tr("ex.loading")) + "</p>";
        return "<div class=\"exmsg\"><p>" + html_escape(loc.tr("ex.failed")) + "</p><div class=\"sbtns\">" + btn("primary", "cretry", "cards", ico("refresh") + html_escape(loc.tr("tryagain"))) + "</div></div>";
    }
    const auto rows = visible_catalog_rows(s);
    std::string h;
    for (const CatalogRow* r : rows) h += card_html(s, loc, *r);
    // Empty spacers behave like cards in the wrapping row (same flex basis, no height), so the cards of a short last row keep the width of the others.
    if (!rows.empty())
        for (int i = 0; i < 8; ++i) h += "<div class=\"cardfill\"></div>";
    if (ex.category == "fav") {   // the player's own list: nothing more to load from the website
        if (!rows.empty()) return h;
        const bool none = ex.fav_rows.empty();
        return "<div class=\"exmsg\"><p class=\"muted\">" + html_escape(loc.tr(none ? "fav.none" : "ex.nothing")) + "</p><div class=\"sbtns\">" + btn("sec", none ? "ccat|" : "cclear", "cards", html_escape(loc.tr(none ? "fav.none.go" : "ex.clear"))) + "</div></div>";
    }
    const bool filtered_empty = rows.empty() && !ex.nexus_loading;
    if (filtered_empty) {
        h += "<div class=\"exmsg\"><p class=\"muted\">" + html_escape(loc.tr("ex.nothing")) + "</p>";
        if (ex.ps3_only || ex.hide_programs || !ex.category.empty() || !ex.q.empty()) h += "<div class=\"sbtns\">" + btn("sec", "cclear", "cards", html_escape(loc.tr("ex.clear"))) + "</div>";
        h += "</div>";
    }
    if (nexus_wanted) {
        if (ex.nexus_loading) {
            h += "<div class=\"more\"><span class=\"muted\">" + html_escape(loc.tr("nx.loading")) + "</span></div>";
        } else if (!ex.nexus_error.empty()) {
            h += "<div class=\"more\">" + notice("warn", "!", html_escape(ex.nexus_error), btn("small", "nxretry", "cards", ico("refresh") + html_escape(loc.tr("tryagain")))) + "</div>";
        } else if (ex.nexus_loaded && !filtered_empty && int64_t(ex.nexus_rows.size()) < ex.nexus_total) {
            const int64_t left = ex.nexus_total - int64_t(ex.nexus_rows.size());
            h += "<div class=\"more\">" + btn("sec wide", "nxmore", "cards", ico("plus") + html_escape(loc.tr("nx.more2", {std::to_string(std::min<int64_t>(left, 24)), std::to_string(ex.nexus_rows.size()), std::to_string(ex.nexus_total)}))) + "</div>";
        } else if (ex.nexus_loaded && !rows.empty() && ex.nexus_total > 0) {
            h += "<div class=\"more\"><span class=\"muted small\">" + html_escape(loc.tr("nx.all_shown", {std::to_string(ex.nexus_total)})) + "</span></div>";
        }
    }
    return h;
}

// --- the side panel -------------------------------------------------------------------------------------------------

namespace {

std::string variant_picker(const AppState& s, const Localizer& loc, const CatalogRow& c, bool with_button) {
    const ExploreState& ex = s.ex;
    std::string h;
    if (main_variants(c) > 1) {
        h += "<div class=\"sect\">" + html_escape_up(loc.tr("ex.pick")) + "</div>";
        const CatalogVariantRow* cur = chosen_variant(ex, c);
        for (const auto& v : c.variants) {
            if (v.optional) continue;
            const bool on = cur && cur->id == v.id;
            std::string detail = pick_text(v.description, s.lang);
            if (v.size) detail += std::string(detail.empty() ? "" : " · ") + human_size(v.size);
            h += std::string("<div class=\"opt") + (on ? " cur" : "") + "\" data-act=\"cvar|" + html_escape(c.id) + "|" + html_escape(v.id) + "\" data-nav=\"" + (with_button ? "side" : "modal") + "\"><span class=\"rad\"></span><div><b>" +
                 html_escape(pick_text(v.label, s.lang)) + "</b>" + (v.recommended ? " <span class=\"tag on\">" + html_escape(loc.tr("ex.rec")) + "</span>" : "") + "<div>" + html_escape(detail) + "</div></div></div>";
        }
    }
    if (extra_variants(c) > 0) {
        h += "<div class=\"sect\">" + html_escape_up(loc.tr("ex.extras")) + "</div>";
        auto it = ex.extras.find(c.id);
        for (const auto& v : c.variants) {
            if (!v.optional) continue;
            const bool on = it != ex.extras.end() && it->second.count(v.id);
            std::string detail = pick_text(v.description, s.lang);
            if (v.size) detail += std::string(detail.empty() ? "" : " · ") + human_size(v.size);
            h += std::string("<div class=\"opt chk") + (on ? " cur" : "") + "\" data-act=\"cx|" + html_escape(c.id) + "|" + html_escape(v.id) + "\" data-nav=\"" + (with_button ? "side" : "modal") + "\"><span class=\"box\">" +
                 (on ? ico("check") : std::string()) + "</span><div><b>" + html_escape(pick_text(v.label, s.lang)) + "</b><div>" + html_escape(detail) + "</div></div></div>";
        }
    }
    return h;
}

std::string install_button_label(const AppState& s, const Localizer& loc, const CatalogRow& c) {
    const CatalogVariantRow* cur = chosen_variant(s.ex, c);
    std::string label = cur && main_variants(c) > 1 ? loc.tr("ex.install_var", {pick_text(cur->label, s.lang)}) : loc.tr("ex.install");
    auto it = s.ex.extras.find(c.id);
    if (it != s.ex.extras.end() && !it->second.empty()) label += " " + loc.tr("ex.plus_extra");
    return label;
}

// text with blank lines and line breaks to HTML paragraphs (already escaped)
// Pages on GitHub use emoji and dingbats the window's fonts do not have: they would show as empty boxes, so they are left out.
std::string without_emoji(const std::string& text) {
    std::string out;
    for (size_t i = 0; i < text.size();) {
        const unsigned char b = static_cast<unsigned char>(text[i]);
        const size_t n = b < 0x80 ? 1 : b < 0xE0 ? 2 : b < 0xF0 ? 3 : 4;
        const auto at = [&](size_t k) { return i + k < text.size() ? static_cast<unsigned char>(text[i + k]) & 0x3Fu : 0u; };
        const unsigned cp = n == 3 ? ((b & 0x0Fu) << 12) | (at(1) << 6) | at(2) : 0;
        const bool drop = n == 4 || (cp >= 0x2600 && cp <= 0x27BF) || (cp >= 0x2B00 && cp <= 0x2BFF) || cp == 0xFE0F || cp == 0x200D;
        if (!drop) {
            out.append(text, i, n);
        } else if (i + n < text.size() && text[i + n] == ' ' && (out.empty() || out.back() == ' ' || out.back() == '\n')) {
            i += 1;   // and the space that followed it
        }
        i += n;
    }
    return out;
}

std::string paragraphs(const std::string& raw) {
    const std::string text = without_emoji(raw);
    std::string out, line;
    auto flush = [&] {
        if (!line.empty()) out += "<p>" + line + "</p>";
        line.clear();
    };
    size_t i = 0;
    while (i < text.size()) {
        if (text[i] == '\n') {
            if (i + 1 < text.size() && text[i + 1] == '\n') {
                flush();
                while (i < text.size() && text[i] == '\n') ++i;
                continue;
            }
            line += "<br/>";
            ++i;
            continue;
        }
        const size_t j = text.find('\n', i);
        line += html_escape(text.substr(i, j == std::string::npos ? std::string::npos : j - i));
        i = j == std::string::npos ? text.size() : j;
    }
    flush();
    return out;
}

std::string file_detail(const AppState& s, const CatalogVariantRow& v) {
    std::string d;
    auto add = [&](const std::string& x) {
        if (!x.empty()) d += (d.empty() ? "" : " · ") + x;
    };
    add(v.version.empty() ? "" : "v" + v.version);
    add(v.size ? human_size(v.size) : "");
    add(pick_text(v.description, s.lang));
    return d;
}

// One file of a Nexus page: its own button and its own state (the unit of installing is the file, not the mod).
std::string nexus_file_row(const AppState& s, const Localizer& loc, const CatalogRow& c, const CatalogVariantRow& v, bool blocked, bool head, const ModRow* on_top) {
    const ModRow* inst = installed_file_row(s, c, v);
    const Job* job = file_job(s, c.id, v.id);
    const NexusAccount& nx = s.nexus;
    const auto failed = s.ex.file_failed.find(c.id + "|" + v.id);
    std::string tags;
    if (v.recommended) tags += " <span class=\"tag on\">" + html_escape(loc.tr("ex.rec")) + "</span>";
    if (v.unsupported) tags += " <span class=\"tag off\">" + html_escape(loc.tr("nx.unsupported")) + "</span>";
    std::string act;
    const bool file_blocked = blocked || compat_of_file(c, v).pre_block;
    if (job) {
        act = "<div class=\"fbar\"><div class=\"pl\"><span>" + html_escape(step_text(loc, *job)) + " " + std::to_string(job_percent(*job)) + "%</span><span class=\"jb\" data-act=\"cancel|" + std::to_string(job->id) +
              "\" data-nav=\"side\" title=\"" + html_escape(loc.tr("cancel")) + "\">×</span></div><div class=\"bar\"><i style=\"width:" + std::to_string(job_percent(*job)) + "%\"></i></div></div>";
    } else if (inst && inst == on_top) {   // its buttons are at the top of the panel
        act = "<span class=\"state\">" + ico("check") + "<span>" + html_escape(loc.tr("ex.installed")) + "</span></span>";
    } else if (inst) {
        act = (inst->update.empty() ? installed_button(loc, *inst, "btn small") : update_button(loc, *inst, "small primary")) + (head ? see_in_library(loc, *inst, "small sec") : std::string());
    } else if (v.unsupported) {
        act = btn("small sec", "nxpage|" + c.id, "side", ico("globe") + html_escape(loc.tr("nx.page.open")));
    } else if (file_blocked) {
        act = "<span class=\"tag off\">" + html_escape(loc.tr("compat.tag.block")) + "</span>" + btn("small sec", "nxpage|" + c.id, "side", ico("globe") + html_escape(loc.tr("nx.page.open")));
    } else if (blocked || !nx.signed_in) {
        act.clear();
    } else if (failed != s.ex.file_failed.end()) {
        act = btn("small sec", "nxf|" + c.id + "|" + v.id, "side", ico("refresh") + html_escape(loc.tr("tryagain")));
    } else {
        const bool site = nx.user_known && !nx.premium;
        act = btn("small sec", "nxf|" + c.id + "|" + v.id, "side", ico(site ? "globe" : "down") + html_escape(loc.tr(site ? "nx.file.site" : "ex.install")));
    }
    std::string h = "<div class=\"frow\"><div class=\"finfo\"><b>" + html_escape(pick_text(v.label, s.lang)) + "</b>" + tags + "<div class=\"fd\">" + html_escape(file_detail(s, v)) + "</div>";
    if (failed != s.ex.file_failed.end()) h += "<div class=\"icap err\"><b>" + html_escape(loc.tr("ex.failed2")) + "</b> " + html_escape(failed->second) + "</div>";
    return h + "</div><div class=\"fact\">" + act + "</div></div>";
}

std::string nexus_file_rows(const AppState& s, const Localizer& loc, const CatalogRow& c, bool blocked, bool head, const ModRow* on_top) {
    std::string h;
    if (main_variants(c) > 0) {
        h += "<div class=\"sect\">" + html_escape_up(loc.tr("nx.files.main")) + " <span class=\"muted\">· " + html_escape(loc.tr("nx.files.main_hint")) + "</span></div>";
        for (const auto& v : c.variants)
            if (!v.optional) h += nexus_file_row(s, loc, c, v, blocked, head, on_top);
    }
    if (extra_variants(c) > 0) {
        h += "<div class=\"sect\">" + html_escape_up(loc.tr("nx.files.extra")) + "</div>";
        for (const auto& v : c.variants)
            if (v.optional) h += nexus_file_row(s, loc, c, v, blocked, head, on_top);
    }
    return h;
}

// What "Install the recommended" would install: the author's recommended main files (else the first main file that opens), not yet installed.
std::vector<const CatalogVariantRow*> recommended_files(const AppState& s, const CatalogRow& c) {
    std::vector<const CatalogVariantRow*> out;
    const CatalogVariantRow* first = nullptr;
    for (const auto& v : c.variants) {
        if (v.optional || v.unsupported) continue;
        if (!first) first = &v;
        if (v.recommended && !installed_file_row(s, c, v)) out.push_back(&v);
    }
    bool any_rec = false;
    for (const auto& v : c.variants)
        if (!v.optional && !v.unsupported && v.recommended) any_rec = true;
    if (!any_rec && first && !installed_file_row(s, c, *first)) out.push_back(first);
    return out;
}

std::string kv_cell(const std::string& label, const std::string& value) { return "<div class=\"kcell\"><span class=\"kl\">" + html_escape_up(label) + "</span><span class=\"kvv\">" + value + "</span></div>"; }

/// The end of the panel, for who read it all: the mod's page and its author's. (The same two are links beside the name; "|end" keeps the controller's stops apart.)
std::string page_buttons(const Localizer& loc, const std::string& page, const char* label, const std::string& author) {
    return "<div class=\"sbtns pact\">" + btn("sec", page + "|end", "side", ico("globe") + html_escape(loc.tr(label))) + (author.empty() ? std::string() : btn("sec", author + "|end", "side", ico("globe") + html_escape(loc.tr("ex.author.page")))) + "</div>";
}

std::string nexus_side_html(const AppState& s, const Localizer& loc, const CatalogRow& c, bool head) {
    const Job* job = catalog_job(s, c.id);
    const bool waiting = s.ex.waiting.count(c.id) > 0;
    const NexusAccount& nx = s.nexus;
    const CompatInfo& cp = compat_of_row(c);
    const bool open = s.ex.desc_open.count(c.id) > 0;
    const std::string desc = pick_text(c.description, s.lang);
    // 1 · small picture beside the title, "by Author ↗ · Page on Nexus ↗"
    // (`head` false: the Library's panel already shows the picture and the name above its tabs, so its "Mod page" tab does not repeat them)
    const std::string by = "<div class=\"by\">" + html_escape(loc.tr("ex.by_pre")) + " <span class=\"link ext\" data-act=\"nxauthor|" + html_escape(c.id) + "\" data-nav=\"side\">" + html_escape(c.author) + " " + ico("globe") +
                           "</span> · <span class=\"link ext\" data-act=\"nxpage|" + html_escape(c.id) + "\" data-nav=\"side\">" + html_escape(loc.tr("nx.page_on")) + " " + ico("globe") + "</span></div>";
    const std::string pictures = head ? gallery_html(s, loc, c.id) : std::string();
    std::string h = !pictures.empty() ? pictures + "<h2 class=\"h20\">" + html_escape(display_name(loc, c.name)) + "</h2>" + by : head ? "<div class=\"phead\"><div class=\"pthumb\" style=\"" + pic_style(s, c) + "\"></div><div class=\"ptitle\"><h2 class=\"h20\">" + html_escape(display_name(loc, c.name)) + "</h2>" + by + "</div></div>" : std::string();   // the Library says all this above its tabs
    // 2 · short description, 2 lines + Read more
    const bool long_desc = desc.size() > 60;   // may be more than two lines: App::fit_description measures it and takes the button away when it is not
    h += "<div class=\"pdesc" + std::string(open || !long_desc ? " open" : "") + "\">" + html_escape(desc) + "</div>";
    // the main action beside "Read more": always in the same place, however many notices the mod has; the open text pushes both down
    const bool blocked = cp.pre_block || is_other_manager(c);
    std::string go, note;
    if (!waiting && c.detail_loaded && !blocked && nx.signed_in && !job)
        if (const auto rec = recommended_files(s, c); !rec.empty()) {
            go = fully_covered(s, c) ? btn("sec", "nxrec|" + c.id, "side", html_escape(loc.tr("sb.anyway")))
                                     : btn("primary", "nxrec|" + c.id, "side", ico("down") + html_escape(loc.tr(rec.size() == 1 ? "nx.rec.one" : "nx.rec.n", {std::to_string(rec.size())})));
            if (nx.user_known && !nx.premium) note = "<div class=\"muted small freenote\">" + html_escape(loc.tr(c.supports_manager ? "nx.free.note" : "nx.free.nomanager")) + "</div>";
        }
    // no account yet: Install is there all the same; it shows the steps of the key and then goes on by itself
    if (!nx.signed_in && !waiting && !blocked && !job && installed_files(s, c) == 0) go = btn("primary", "cinst|" + c.id, "side", ico("down") + html_escape(loc.tr("ex.install")));
    if (detail::item_randomizer(c.name) && !job && installed_files(s, c) == 0) {   // ours first; theirs stays possible, below
        h += notice("info", ico("shuffle"), "<span class=\"small\">" + html_escape(loc.tr("fail.rnd")) + "</span>");
        if (!go.empty()) note = "<div class=\"sbtns tight\">" + btn("small sec", (nx.signed_in ? "nxrec|" : "cinst|") + c.id, "side", ico("down") + html_escape(loc.tr("ownrnd.this"))) + "</div>" + note;
        go = btn("primary", "rnd", "side", ico("shuffle") + html_escape(loc.tr("fail.rnd.go")));
    }
    // nothing more to install, or something to update: "Installed" or "Update to ..." takes the place of Install
    const ModRow* here = head && !job && !waiting ? panel_mod_of(s, c) : nullptr;
    if (here && !here->update.empty()) go.clear(), note.clear();
    else if (!go.empty()) here = nullptr;
    if (head && !here) go += favorite_button(s, loc, c.id, go.empty());   // after Install: the main button is the first one the controller reaches
    if (long_desc || !go.empty())
        h += "<div class=\"rmore\">" + (long_desc ? "<span class=\"link small dmore\" data-act=\"descmore|" + html_escape(c.id) + "\" data-nav=\"side\">" + html_escape(loc.tr(open ? "ex.read_less" : "ex.read_more")) + " " + ico(open ? "tup" : "tdown") + "</span>" : std::string()) + go + "</div>" + note;
    if (here) h += install_done_html(s, loc, c, *here, head);
    // 3 · what the analysis found (PS5 remake, a program the mod needs, ...): the same words as everywhere else
    if (adapts_on_install(c.nexus_mod_id)) {
        const bool have = installed_files(s, c) > 0;
        h += notice("info", "i", "<span class=\"small\"><b>" + html_escape(loc.tr("tag.adapted")) + ".</b> " + html_escape(loc.tr(have ? "adapted.done" : "adapted.will")) + "</span>");
    }
    if (is_other_manager(c)) h += notice("info", "i", "<span class=\"small\">" + html_escape(loc.tr("ex.other_manager")) + "</span>");
    h += covered_box_html(s, loc, c);
    h += needs_block_html(s, loc, c);
    h += compat_notices_html(loc, s.lang, cp, 2, btn("small", "ps3wrong|" + c.id, "side", ico("globe") + html_escape(loc.tr("ps3.wrong"))));
    if (waiting) {
        h += notice("info", "i", "<span class=\"small\">" + html_escape(loc.tr("nx.waiting")) + "</span>");
        h += "<div class=\"sbtns\">" + btn("small ghost", "nxwaitstop|" + c.id, "side", html_escape(loc.tr("cancel"))) + "</div>";
    }
    // 4 · the files (a download started for the whole page, e.g. from an nxm link, shows its progress first)
    if (job && job->key == c.id) h += install_progress_html(s, loc, *job, false);
    if (c.files_note == "signin") {
        h += notice("info", "i", "<span class=\"small\">" + html_escape(loc.tr("nx.files.signin")) + "</span>", btn("small", "nxlogin", "side", html_escape(loc.tr("nx.signin.btn"))));
    } else if (c.files_note.compare(0, 5, "error") == 0) {
        h += notice("warn", "!", "<span class=\"small\">" + html_escape(loc.tr("nx.files.error")) + "</span>", btn("small", "nxdetail|" + c.id, "side", ico("refresh") + html_escape(loc.tr("tryagain"))));
    } else if (!c.detail_loaded) {
        h += "<p class=\"muted small\">" + html_escape(loc.tr("nx.files.loading")) + "</p>";
    } else {
        if (!nx.signed_in) h += notice("info", "i", "<span class=\"small\">" + html_escape(loc.tr("nx.signin.hint")) + "</span>", btn("small", "nxlogin", "side", html_escape(loc.tr("nx.signin.to_install"))));
        h += nexus_file_rows(s, loc, c, blocked, head, here);
    }
    // 5 · the Library
    if (c.detail_loaded) {
        const bool in_rows = std::any_of(c.variants.begin(), c.variants.end(), [&](const CatalogVariantRow& v) { return installed_file_row(s, c, v) != nullptr; });   // those rows have the button
        if (head && !here && !in_rows && installed_files(s, c) > 0) h += "<div class=\"sbtns\">" + btn("small sec", "viewlib|" + (installed_row_of(s, c) ? installed_row_of(s, c)->name : std::string()), "side", ico("folder") + html_escape(loc.tr("ex.see_lib"))) + "</div>";
    }
    // 6 · the facts in a 3-column grid
    h += "<div class=\"kvg\">";
    h += kv_cell(loc.tr("kv.version"), html_escape(c.version.empty() ? "—" : c.version));
    h += kv_cell(loc.tr("ex.kv.size"), html_escape(c.size ? human_size(c.size) : "—"));
    h += kv_cell(loc.tr("nx.kv.downloads"), html_escape(c.downloads ? format_count(c.downloads, s.lang) : "—"));
    h += kv_cell(loc.tr("ex.kv.category"), html_escape(category_label(loc, c.category)));
    h += kv_cell(loc.tr("kv.online"), online_text(loc, c.online));
    h += kv_cell(loc.tr("kv.coop"), "<span class=\"okc\">" + html_escape(loc.tr("kv.coop.yes")) + "</span>");
    h += kv_cell(loc.tr("nx.kv.updated"), html_escape(format_date(c.updated.empty() ? c.created : c.updated, s.lang).empty() ? "—" : format_date(c.updated.empty() ? c.created : c.updated, s.lang)));
    h += "</div>";
    // 7 · the long text
    if (!c.details.empty()) h += "<div class=\"sect\">" + html_escape_up(loc.tr("nx.about")) + "</div>" + paragraphs(c.details);
    return h + page_buttons(loc, "nxpage|" + c.id, "nx.open_on", c.author.empty() ? std::string() : "nxauthor|" + c.id);
}

std::string side_html(const AppState& s, const Localizer& loc, const CatalogRow& c, bool head = true) {
    if (c.nexus_mod_id > 0) return nexus_side_html(s, loc, c, head);   // a mod found on Nexus; a catalog entry that points at Nexus uses the generic panel
    const ModRow* inst = installed_row_of(s, c);
    const Job* job = catalog_job(s, c.id);
    // One order for every mod, wherever it lives: picture, name, author and page, what it is, Install, the choices, the notices, the facts, the long text, the page's buttons.
    const std::string repo = github_repo_of(c.homepage), owner = repo.substr(0, repo.find('/'));
    const bool github = !repo.empty(), nexus = !github && c.kind == "nexus", linked = !c.homepage.empty();
    const std::string author = c.author.empty() ? owner : c.author;
    std::string h;
    std::string by = "<div class=\"by\">" + (github ? html_escape(loc.tr("ex.by_pre")) + " <span class=\"link ext\" data-act=\"cauthor|" + html_escape(c.id) + "\" data-nav=\"side\">" + html_escape(author) + " " + ico("globe") + "</span>" : html_escape(loc.tr("ex.by", {author})));
    if (linked) by += " · <span class=\"link ext\" data-act=\"curl|" + html_escape(c.id) + "\" data-nav=\"side\">" + html_escape(loc.tr(github ? "gh.page_on" : nexus ? "nx.page_on" : "ex.page_on")) + " " + ico("globe") + "</span>";
    else by += " · " + html_escape(source_label_of(loc, c.source));
    by += "</div>";
    if (const std::string pictures = head ? gallery_html(s, loc, c.id) : std::string(); !pictures.empty()) h = pictures + "<h2 class=\"h20\">" + html_escape(display_name(loc, c.name)) + "</h2>" + by;
    else if (head) h = "<div class=\"phead\"><div class=\"pthumb\" style=\"" + pic_style(s, c) + "\"></div><div class=\"ptitle\"><h2 class=\"h20\">" + html_escape(display_name(loc, c.name)) + "</h2>" + by + "</div></div>";
    // what it is, and Install beside "Read more"
    const std::string desc = pick_text(c.description, s.lang);
    const bool open = s.ex.desc_open.count(c.id) > 0, long_desc = desc.size() > 60;   // App::fit_description measures it
    const bool can = !job && !inst && !c.soon && c.installable;
    const std::string failed = can ? install_failed_html(s, loc, c, btn("primary", "cinstgo|" + c.id, "side", ico("refresh") + html_escape(loc.tr("tryagain")))) : std::string();
    h += "<div class=\"pdesc" + std::string(open || !long_desc ? " open" : "") + "\">" + html_escape(desc) + "</div>";
    std::string go, rnd_note;
    if (can && failed.empty()) go = fully_covered(s, c) ? btn("sec", "cinstgo|" + c.id, "side", html_escape(loc.tr("sb.anyway"))) : btn("primary", "cinstgo|" + c.id, "side", ico("down") + html_escape(install_button_label(s, loc, c)));
    if (detail::item_randomizer(c.name) && !job && !inst && !c.soon) {   // ours first; theirs stays possible, below
        h += notice("info", ico("shuffle"), "<span class=\"small\">" + html_escape(loc.tr("fail.rnd")) + "</span>");
        if (!go.empty()) rnd_note = "<div class=\"sbtns tight\">" + btn("small sec", "cinstgo|" + c.id, "side", ico("down") + html_escape(loc.tr("ownrnd.this"))) + "</div>";
        go = btn("primary", "rnd", "side", ico("shuffle") + html_escape(loc.tr("fail.rnd.go")));
    }
    if (head && !(inst && !job)) go += favorite_button(s, loc, c.id, go.empty());   // after Install: the main button is the first one the controller reaches. Installed: on that line
    if (long_desc || !go.empty())
        h += "<div class=\"rmore\">" + (long_desc ? "<span class=\"link small dmore\" data-act=\"descmore|" + html_escape(c.id) + "\" data-nav=\"side\">" + html_escape(loc.tr(open ? "ex.read_less" : "ex.read_more")) + " " + ico(open ? "tup" : "tdown") + "</span>" : std::string()) + go + "</div>";
    h += rnd_note;
    if (job) {
        h += install_progress_html(s, loc, *job, c.generated);
    } else if (c.soon) {
        h += "<div class=\"sbtns\">" + btn("disabled", "", "side", html_escape(loc.tr("soon")), true) + "</div>";
    } else if (inst) {
        h += install_done_html(s, loc, c, *inst, head);
    }
    h += failed;
    // the choices sit right under the button they change
    if (can) {
        if (c.generated)
            for (const auto& o : c.gen_options) {
                h += "<div class=\"sect\">" + html_escape_up(loc.tr("gen." + o.id + ".title")) + "</div><div class=\"sbtns\">";
                const std::string cur = option_choice(s.ex, c, o);
                for (const auto& ch : o.choices)
                    h += btn(std::string("small") + (cur == ch ? " primary" : ""), "copt|" + c.id + "|" + o.id + "|" + ch, "side", html_escape(loc.tr("gen." + o.id + "." + ch)));
                h += "</div>";
            }
        h += variant_picker(s, loc, c, true);
    }
    h += covered_box_html(s, loc, c);
    if (c.generated) {
        h += notice("info", "i", "<span class=\"small\">" + loc.tr("ex.gen.note") + "</span>");
        if (c.id == "ptbr") h += notice("info", "i", "<span class=\"small\">" + loc.tr("ex.gen.standalone") + "</span>");
    }
    std::string rows;
    if (!c.requires_names.empty()) {
        std::string names;
        for (size_t i = 0; i < c.requires_names.size(); ++i) names += (i ? ", " : "") + c.requires_names[i];
        rows += "<div>" + html_escape(loc.tr("ex.kv.needs")) + "</div><div>" + html_escape(loc.tr("ex.needs.value", {names})) + "</div>";
    }
    if (main_variants(c) > 1 || extra_variants(c) > 0) {
        std::string v = std::to_string(main_variants(c));
        if (extra_variants(c)) v += " + " + loc.tr("ex.extras_n", {std::to_string(extra_variants(c))});
        rows += "<div>" + html_escape(loc.tr("ex.kv.variants")) + "</div><div>" + html_escape(v) + "</div>";
    }
    if (!rows.empty()) h += "<div class=\"kv\">" + rows + "</div>";
    if (github && !c.generated && c.certified) h += "<div class=\"cert\">" + ico("check") + "<span>" + html_escape(loc.tr("gh.certified")) + "</span></div>";
    // the facts (what is not known about a mod that is not on GitHub is left out)
    const std::string when = format_date(c.updated.empty() ? c.created : c.updated, s.lang);
    const auto fact = [&](const char* label, const std::string& value) { return value.empty() && !github ? std::string() : kv_cell(loc.tr(label), html_escape(value.empty() ? "—" : value)); };
    h += "<div class=\"kvg\">" + fact("kv.version", c.version) + fact("ex.kv.size", c.size ? human_size(c.size) : std::string()) + fact("nx.kv.downloads", c.downloads ? format_count(c.downloads, s.lang) : std::string()) +
         kv_cell(loc.tr("ex.kv.category"), html_escape(category_label(loc, c.category))) + kv_cell(loc.tr("kv.online"), online_text(loc, c.online)) + kv_cell(loc.tr("kv.coop"), "<span class=\"okc\">" + html_escape(loc.tr("kv.coop.yes")) + "</span>") +
         fact("nx.kv.updated", when) + "</div>";
    const std::string news = pick_text(c.changelog, s.lang);
    if (!news.empty()) h += "<div class=\"sect\">" + html_escape_up(loc.tr("ex.news")) + "</div><p class=\"small\">" + html_escape(news) + "</p>";
    if (const std::string about = pick_text(c.details, s.lang); !about.empty()) h += "<div class=\"sect\">" + html_escape_up(loc.tr("nx.about")) + "</div>" + paragraphs(about);
    if (linked) h += page_buttons(loc, "curl|" + c.id, github ? "gh.open_on" : nexus ? "nx.open_on" : "ex.page.open", github ? "cauthor|" + c.id : std::string());
    return h;
}

}  // namespace

std::string catalog_page_html(const AppState& s, const Localizer& loc, const std::string& catalog_id) {
    const CatalogRow* r = find_catalog_row(s.ex, catalog_id);
    if (!r) return "<p class=\"muted small\">" + html_escape(loc.tr(s.ex.loading || s.ex.nexus_loading ? "page.loading" : "page.missing")) + "</p>";
    return side_html(s, loc, *r, false);
}

std::string explore_html(const AppState& s, const Localizer& loc) {
    const ExploreState& ex = s.ex;
    std::string h = "<div class=\"body\"><div class=\"main\">";
    // notices about the sources
    bool stale = false;
    for (const auto& src : ex.view.sources) stale = stale || src.stale;
    if (ex.loaded && stale) h += notice("info", "i", html_escape(loc.tr("ex.stale")));
    if (ex.loaded)
        for (const auto& src : ex.view.sources)
            if (!src.ok && src.url != "(built in)") h += notice("warn", "!", html_escape(loc.tr("ex.srcfail", {src.url})));
    // row 1: search + order (+ "search on Nexus" when typing)
    h += "<div class=\"fbox\" id=\"fbox\"><div class=\"fkey\">" + (s.prompt == "kbm" ? std::string() : filters_glyph(s)) + "<span class=\"fkl\">" + html_escape(loc.tr("prompt.filters")) + "</span></div><div class=\"frows\">";
    h += "<div class=\"filters\"><div class=\"search" + std::string(ex.q.empty() ? " noq" : "") + "\" id=\"qbox\">" + ico("search") + "<input type=\"text\" id=\"q\" value=\"" + html_escape(ex.q) + "\" placeholder=\"" + html_escape(loc.tr("ex.search")) + "\" data-nav=\"filters\"/><div class=\"qx\" data-act=\"qclear\" data-nav=\"filters\" data-hint=\"" + html_escape(loc.tr("ex.search.clear")) + "\">" + ico("x") + "</div></div>";
    h += "<span class=\"seg\">";
    for (const auto& [k, icon] : {std::pair<const char*, const char*>{"popular", "star"}, {"recent", "clock"}, {"updated", "update"}})
        h += std::string("<span class=\"segb") + (ex.sort == k ? " cur" : "") + "\" data-act=\"csort|" + k + "\" data-nav=\"filters\">" + ico(icon) + html_escape(loc.tr(std::string("ex.sort.") + k)) + "</span>";
    h += "</span>";
    if (ex.source != "github" && fold_text(ex.q).size() >= 2 && ex.q != ex.nexus_q) h += btn("small", "nxsearch", "filters", ico("search") + html_escape(loc.tr("nx.search.go")));
    h += "</div>";
    if (ex.nexus_loaded && ex.nexus_stale && ex.source != "github") h += notice("info", "i", html_escape(loc.tr("nx.stale")));
    // categories present in the catalog
    std::vector<std::string> cats;
    for (const auto& r : ex.view.rows)
        if (!r.hidden && std::find(cats.begin(), cats.end(), r.category) == cats.end()) cats.push_back(r.category);
    for (const auto& r : ex.nexus_rows)
        if (!r.hidden && std::find(cats.begin(), cats.end(), r.category) == cats.end()) cats.push_back(r.category);
    std::sort(cats.begin(), cats.end(), [](const std::string& a, const std::string& b) {
        static const char* order[] = {"language", "visual", "fixes", "gameplay", "other"};
        auto rank = [](const std::string& c) {
            for (size_t i = 0; i < 5; ++i)
                if (c == order[i]) return int(i);
            return 9;
        };
        return rank(a) != rank(b) ? rank(a) < rank(b) : a < b;
    });
    auto toggle = [&](const char* act, bool on, const std::string& label, const std::string& hint) {
        return std::string("<span class=\"chip tgl") + (on ? " cur" : "") + "\" data-act=\"" + act + "\" data-nav=\"filters\" data-hint=\"" + html_escape(hint) + "\"><span class=\"cbx\">" +
               (on ? ico("check") : std::string()) + "</span>" + html_escape(label) + "</span>";
    };
    h += std::string("<div class=\"chips\">") + toggle("fps3", ex.ps3_only, loc.tr("ex.ps3only"), loc.tr("hint.fps3")) + toggle("fprog", ex.hide_programs, loc.tr("ex.hideprog"), loc.tr("hint.fprog"));
    h += "<span class=\"chip" + std::string(ex.category.empty() ? " cur" : "") + "\" data-act=\"ccat|\" data-nav=\"filters\">" + ico("grid") + html_escape(loc.tr("ex.all")) + "</span>";
    for (const auto& c : cats)
        h += std::string("<span class=\"chip") + (ex.category == c ? " cur" : "") + "\" data-act=\"ccat|" + html_escape(c) + "\" data-nav=\"filters\">" + ico(category_icon(c)) + html_escape(category_label(loc, c)) + "</span>";
    h += std::string("<span class=\"chip favc") + (ex.category == "fav" ? " cur" : "") + "\" data-act=\"ccat|fav\" data-nav=\"filters\" data-hint=\"" + html_escape(loc.tr("fav.filter.hint")) + "\">" + ico(ex.category == "fav" ? "mark_on" : "mark") + "<span class=\"fl\">" + html_escape(loc.tr("fav.filter")) + "</span></span>";
    h += "</div></div></div>";
    // the sources line went from above the list to its end: two rows of filters, and the cards get the height
    h += untested_line_html(s, loc);
    h += "<div class=\"pane\"><div class=\"scroll\" id=\"listscroll\"><div class=\"grid\" id=\"catgrid\">" + explore_grid_html(s, loc) + "</div><div class=\"srcline muted small\">" + html_escape(loc.tr("ex.source_line")) + "</div></div></div></div><div class=\"side\"><div class=\"sidein\" id=\"sidescroll\">";
    return h + explore_side_html(s, loc) + "</div></div></div>";
}

const CatalogRow* explore_selected(const AppState& s) {
    if (const CatalogRow* sel = find_catalog_row(s.ex, s.ex.sel)) return sel;
    const auto rows = visible_catalog_rows(s);
    return rows.empty() ? nullptr : rows.front();
}

std::string explore_side_html(const AppState& s, const Localizer& loc) {
    const CatalogRow* sel = explore_selected(s);
    return sel ? side_html(s, loc, *sel) : std::string();
}

// --- collections ----------------------------------------------------------------------------------------------------

// Show the ready-made collections of the catalogue under the paste field of the install tab. Easy to switch off: set to false.
constexpr bool kShowReadyCollections = true;

namespace {

/// The start of a code on one line: the first eight groups (or 40 characters) and "..." when there is more. The code itself is never cut.
std::string code_line(const std::string& code) {
    std::string one;
    for (char c : code) one += (c == '\n' || c == '\r' || c == '\t') ? ' ' : c;
    size_t groups = 0, cut = one.size();
    for (size_t i = 0; i < one.size(); ++i)
        if (one[i] == '-' && ++groups == 8) {
            cut = i + 1;
            break;
        }
    if (groups < 8 && one.size() > 40) cut = 40;
    return cut < one.size() ? one.substr(0, cut) + "…" : one;
}

std::string char_count_line(const Localizer& loc, const std::string& code, const char* key = "coll.code.count") { return "<div class=\"small muted codecount\">" + html_escape(loc.tr(key, {std::to_string(code.size())})) + "</div>"; }

/// One row of a collection's list: number, name and version on the left, what will happen to it on the right.
std::string source_label_of(const Localizer& loc, const std::string& src) {
    if (src == "Incluído") return loc.tr("src.builtin");
    if (src == "Página") return loc.tr("src.page");
    return src;
}

std::string coll_row(const Localizer& loc, size_t i, const std::string& name, const std::string& version, const std::string& tag_cls, const std::string& tag, const std::string& link, const std::string& lib = {}) {
    // `lib`: the installed mod this line opens in the Library (without one the line only shows)
    const std::string open = lib.empty() ? std::string() : "<span class=\"golib\">" + ico("folder") + html_escape(loc.tr("ex.see_lib")) + "</span>";
    return "<div class=\"crow" + std::string(lib.empty() ? "" : " golibrow") + "\"" + (lib.empty() ? std::string() : " data-act=\"" + html_escape("viewlib|" + lib) + "\"") + " data-nav=\"list\" data-key=\"crow|" + std::to_string(i) + "\"><span class=\"n\">" + std::to_string(i + 1) + "</span><span class=\"cn\" title=\"" + html_escape(display_name(loc, name)) + "\">" + html_escape(display_name(loc, name)) +
           (version.empty() ? "" : " <span class=\"muted small\">" + html_escape(version) + "</span>") + "</span>" + open + link + "<span class=\"tag " + tag_cls + "\">" + html_escape(tag) + "</span></div>";
}

std::string plan_row_html(const Localizer& loc, const PlanRow& r, size_t i, bool done, const LibraryView& lib) {
    std::string cls, tag, link;
    if (r.state == "install") {
        cls = done ? "on" : "on";
        tag = loc.tr("coll.row.install");
    } else if (r.state == "present") {
        cls = "";
        tag = loc.tr("coll.row.present");
    } else if (r.state == "differs") {
        cls = "cf";
        tag = loc.tr("coll.row.differs", {r.installed_version, r.version});
    } else if (r.state == "page") {
        cls = "off";
        tag = loc.tr("coll.row.page");
    } else if (r.state == "unavailable") {
        cls = "off";
        tag = loc.tr("coll.row.unavailable");
    } else {
        cls = "off";
        tag = loc.tr("coll.row.unknown");
    }
    if ((r.state == "unknown" || r.state == "unavailable" || r.state == "page") && !r.homepage.empty())
        link = "<span class=\"link\" data-act=\"curlplan|" + std::to_string(i) + "\" data-nav=\"main\">" + html_escape(loc.tr("coll.page")) + "</span>";
    std::string have;
    for (const ModRow& m : lib.mods)
        if (!m.made_by_manager && m.name == r.name) have = m.name;
    return coll_row(loc, i, r.name == kMergedModName ? loc.tr("merged.short") : r.name, r.version, cls, tag, link, have);
}

}  // namespace

/// The player's own mods in Collections, with the place each has in the order; the search narrows them.
std::string share_rows_html(const AppState& s, const Localizer& loc) {
    const std::string want = fold_text(s.coll.q);
    std::string h;
    size_t at = 0;
    for (const auto& m : s.lib.mods) {
        if (m.made_by_manager || !m.extra.empty()) continue;
        const size_t i = at++;
        if (!want.empty() && fold_text(display_name(loc, m.name)).find(want) == std::string::npos && fold_text(m.name).find(want) == std::string::npos) continue;
        h += coll_row(loc, i, m.name, m.version, m.on ? "on" : "off", loc.tr(m.on ? "coll.row.installed" : "coll.row.off"),
                      m.update.empty() ? "" : "<span class=\"tag upd warnt\">" + html_escape(loc.tr("coll.row.update", {m.update})) + "</span>", m.name);
    }
    return h.empty() ? "<div class=\"cnone\">" + html_escape(loc.tr("coll.search.none", {s.coll.q})) + "</div>" : h;
}

namespace {

std::string share_tab(const AppState& s, const Localizer& loc) {
    const CollectionsState& cs = s.coll;
    std::vector<const ModRow*> mine;
    int on = 0;
    for (const auto& m : s.lib.mods) {
        if (m.made_by_manager || !m.extra.empty()) continue;   // the combined pack is never part of a collection
        mine.push_back(&m);
        on += m.on ? 1 : 0;
    }
    std::string h;
    if (on == 0) {
        h += "<h2 class=\"ch\">" + html_escape(loc.tr("coll.empty.title")) + "</h2><p class=\"cp2\">" + html_escape(loc.tr("coll.empty.body")) + "</p>";
        return h + "<div class=\"cbtns\">" + btn("primary", "go|lib", "main", html_escape(loc.tr("coll.empty.go"))) + "</div>";
    }
    if (cs.share_text.empty()) {
        h += "<h2 class=\"ch\">" + html_escape(plural(loc, "coll.mine", mine.size())) + "</h2><p class=\"small muted cnote\">" + html_escape(loc.tr("coll.coop")) + " " + html_escape(loc.tr("coll.generate.note")) + "</p>";
        h += "<div class=\"csearch\"><div class=\"search" + std::string(cs.q.empty() ? " noq" : "") + "\" id=\"cqbox\">" + ico("search") + "<input type=\"text\" id=\"cq\" value=\"" + html_escape(cs.q) + "\" placeholder=\"" +
             html_escape(loc.tr("coll.search")) + "\" data-nav=\"main\"/><div class=\"qx\" data-act=\"cqclear\" data-nav=\"main\" data-hint=\"" + html_escape(loc.tr("ex.search.clear")) + "\">" + ico("x") + "</div></div></div>";
        h += "<div class=\"scroll clist\" id=\"listscroll\">" + share_rows_html(s, loc) + "</div><div class=\"cbtns\">" + btn("primary", "cshare", "main", html_escape(loc.tr("coll.generate"))) + "</div>";
        return h;
    }
    const bool redone = s.done_btn == "cshare";
    const std::string again = btn(redone ? "done" : "", "cshare", "main", ico(redone ? "check" : "refresh") + html_escape(loc.tr(redone ? "coll.again.done" : "coll.again")));
    h += "<h2 class=\"ch\">" + html_escape(loc.tr("coll.ready")) + "</h2>";
    h += "<p class=\"cp2\">" + html_escape(loc.tr("coll.coop")) + "</p>";
    if (!cs.share_code.empty()) {
        h += "<div class=\"codebox one\" id=\"sharecode\" data-act=\"ccopy|box\" data-nav=\"main\" data-hint=\"" + html_escape(loc.tr("hint.ccopy")) + "\">" + html_escape(code_line(cs.share_code)) + "</div>" + char_count_line(loc, cs.share_code);
        h += "<div class=\"cbtns\">" + btn(cs.copied_left > 0 ? "primary done" : "primary", "ccopy", "main", ico(cs.copied_left > 0 ? "check" : "copy") + html_escape(loc.tr(cs.copied_left > 0 ? "coll.copied_btn" : "coll.copy"))) + btn("", "csave", "main", ico("save") + html_escape(loc.tr("coll.save"))) + again + "</div>";
        if (cs.again) h += notice(cs.again == 1 ? "info" : "ok", cs.again == 1 ? "i" : ico("check"), html_escape(loc.tr(cs.again == 1 ? "coll.again.same" : "coll.again.new")));
        h += notice("ok", ico("check"), html_escape(loc.tr("coll.sent")));
    } else {
        h += notice("info", "i", html_escape(loc.tr("coll.code.toobig")));
        h += "<div class=\"cbtns\">" + btn("primary", "csave", "main", ico("save") + html_escape(loc.tr("coll.save"))) + again + "</div>";
    }
    h += "<p class=\"small muted cnote\">" + html_escape(loc.tr("coll.shared", {std::to_string(cs.share_mods)})) + "</p>";
    return h;
}

std::string install_tab(const AppState& s, const Localizer& loc) {
    const CollectionsState& cs = s.coll;
    std::string h;
    const Job* job = nullptr;
    for (const auto& j : s.jobs)
        if (j.kind == "collection") job = &j;
    if (cs.review) {
        const PlanView& p = cs.plan;
        const bool from_code = cs.plan_source != "catalog";
        h += "<h2 class=\"ch\">" + html_escape(p.mine ? plural(loc, "coll.review.mine", p.rows.size()) : from_code ? plural(loc, "coll.review.title", p.rows.size()) : loc.tr("coll.review.named", {p.name, std::to_string(p.rows.size())})) + "</h2>";
        if (!cs.paste.empty()) h += "<div class=\"codebox one\">" + html_escape(code_line(cs.paste)) + "</div>" + char_count_line(loc, cs.paste, "coll.paste.count");
        if (p.mine && !cs.done && !job) h += notice("warn", "!", loc.tr("coll.mine.warn"));
        h += "<div class=\"scroll clist\" id=\"listscroll\">";
        size_t unknown = 0;
        for (size_t i = 0; i < p.rows.size(); ++i) {
            h += plan_row_html(loc, p.rows[i], i, cs.done, s.lib);
            if (p.rows[i].state == "unknown") ++unknown;
        }
        h += "</div>";
        if (job) {
            h += "<div class=\"pbar cprog\"><div class=\"bar\"><i style=\"width:" + std::to_string(int(job->percent)) + "%\"></i></div><span>" + html_escape(loc.tr("coll.installing", {std::to_string(int(job->percent))})) + "</span></div>";
            return h + "<p class=\"small muted cnote\">" + html_escape(loc.tr("coll.installing.note")) + "</p>";
        }
        if (cs.done) {
            h += notice("ok", ico("check"), html_escape(loc.tr("coll.done.body")));
            return h + "<div class=\"cbtns\">" + btn("primary", "go|lib", "main", html_escape(loc.tr("coll.done.go"))) + btn("", "collclear", "main", html_escape(loc.tr("coll.another"))) + "</div>";
        }
        if (unknown) h += notice("warn", "!", "<span class=\"small\">" + html_escape(plural(loc, "coll.plan.unknown", unknown)) + "</span>");
        const std::string go = loc.tr(p.to_install > 0 ? "coll.plan.both" : "coll.plan.apply");
        h += "<div class=\"cbtns\">" + btn("primary", "cplango", "main", ico("down") + html_escape(go)) + btn("", "collclear", "main", html_escape(loc.tr("cancel"))) + "</div>";
        return h + "<p class=\"small muted cnote\">" + html_escape(loc.tr("coll.plan.undo")) + "</p>";
    }
    h += "<h2 class=\"ch\">" + html_escape(loc.tr("coll.paste.title")) + "</h2>";
    if (cs.paste.empty()) h += "<div class=\"codebox one ph\" id=\"pastebox\" data-act=\"cpaste|box\" data-nav=\"main\">" + html_escape(loc.tr("coll.paste.ph")) + "</div>";
    else h += "<div class=\"codebox one\" id=\"pastebox\" data-act=\"cpaste|box\" data-nav=\"main\">" + html_escape(code_line(cs.paste)) + "</div>" + char_count_line(loc, cs.paste, "coll.paste.count");
    if (!cs.error.empty()) h += notice("err", "!", "<b>" + html_escape(loc.tr("coll.bad.title")) + "</b> " + html_escape(cs.error));
    h += "<div class=\"cbtns\">" + btn("primary", "cpaste", "main", html_escape(loc.tr(cs.error.empty() ? "coll.paste.go" : "coll.paste.again"))) + btn("", "copenfile", "main", ico("folder") + html_escape(loc.tr("coll.open.file"))) + "</div>";
    if (kShowReadyCollections && s.ex.loaded && !s.ex.view.collections.empty()) {
        h += "<div class=\"sect cready\">" + html_escape(loc.tr("coll.list")) + "</div><div class=\"scroll clist\" id=\"listscroll\">";
        for (size_t i = 0; i < s.ex.view.collections.size(); ++i) {
            const CollectionRow& c = s.ex.view.collections[i];
            h += "<div class=\"crow rc\" data-act=\"cinstcoll|" + std::to_string(i) + "\" data-nav=\"main\"><div class=\"cn\"><div class=\"rname\">" + html_escape(display_name(loc, c.name)) + "</div><div class=\"muted small\">" + html_escape(loc.tr("coll.by", {c.author})) + " · " +
                 html_escape(plural(loc, "coll.mods", c.items.size())) + "</div></div><span class=\"btn small\">" + html_escape(loc.tr("coll.view")) + "</span></div>";
        }
        h += "</div>";
    }
    return h;
}

}  // namespace

std::string collections_html(const AppState& s, const Localizer& loc) {
    const bool inst = s.coll.tab == "install";
    std::string h = "<div class=\"body\"><div class=\"main\"><div class=\"pane cpane\"><div class=\"ctabs\">" +
                    btn(std::string("ctab") + (inst ? "" : " cur"), "ctab|share", "main", page_tab_glyph(s, false) + "<span class=\"ctl\">" + html_escape(loc.tr("coll.tab.share")) + "</span>") +
                    btn(std::string("ctab") + (inst ? " cur" : ""), "ctab|install", "main", "<span class=\"ctl\">" + html_escape(loc.tr("coll.tab.install")) + "</span>" + page_tab_glyph(s, true)) + "</div>";
    h += inst ? install_tab(s, loc) : share_tab(s, loc);
    return h + "</div></div></div>";
}

// --- modals ---------------------------------------------------------------------------------------------------------

namespace {

std::string foot(const std::string& inner) { return "<div class=\"mb\">" + inner + "</div>"; }

}  // namespace

// The program that has the nxm links today, in plain words, from its command line (empty when nobody has them or it is ours).
std::string other_handler_name(const std::string& command) {
    std::string exe;
    if (!command.empty() && command[0] == '"') {
        const size_t q = command.find('"', 1);
        exe = command.substr(1, q == std::string::npos ? std::string::npos : q - 1);
    } else {
        exe = command.substr(0, command.find(' '));
    }
    const size_t slash = exe.find_last_of("/\\");
    const std::string leaf = slash == std::string::npos ? exe : exe.substr(slash + 1);
    const std::string l = fold_text(leaf);
    std::string name;
    if (l == "nxmhandler.exe" || l.find("modorganizer") != std::string::npos) name = "Mod Organizer 2";
    else if (l.find("vortex") != std::string::npos) name = "Vortex";
    else if (l.find("nexusmods.app") != std::string::npos || l.find("nexusmods_app") != std::string::npos) name = "Nexus Mods App";
    if (leaf.empty()) return {};
    return name.empty() ? leaf : name + " (" + leaf + ")";
}

// "Today Nexus links open in X. Turning this on makes them open here; turning it off gives them back to X."
std::string handler_warning_html(const NexusAccount& a, const Localizer& loc) {
    if (!a.handler_registered || a.handler_ours) return {};
    const std::string who = other_handler_name(a.handler_other);
    return "<div class=\"warnbox\">" + notice("warn", "!", "<span class=\"small\">" + html_escape(loc.tr(who.empty() ? "nxh.other.unknown" : "nxh.other.named", {who.empty() ? a.handler_other : who})) + "</span>") + "</div>";
}

std::string nexus_login_modal(const AppState& s, const Localizer& loc) {
    const Modal& m = s.modal;
    const NexusAccount& a = s.nexus;
    std::string h = "<h3>" + html_escape(loc.tr(a.signed_in ? "nxa.title" : "nxa.title.connect")) + "</h3>";
    if (a.signed_in) {
        std::string who = a.user_known ? loc.tr("nxa.as", {a.name}) + " · " + loc.tr(a.premium ? "nxa.premium" : "nxa.free") : loc.tr("nxa.saved");
        h += "<div class=\"state\">" + ico("check") + "<span>" + html_escape(who) + "</span></div>";
        if (!a.premium && a.user_known) h += "<p class=\"small muted\">" + html_escape(loc.tr("nxa.free.body")) + "</p>";
        if (a.hourly_remaining >= 0 && a.hourly_limit > 0) h += "<p class=\"small muted\">" + html_escape(loc.tr("nxa.rate", {std::to_string(a.hourly_remaining), std::to_string(a.hourly_limit)})) + "</p>";
    } else {
        if (a.sso_available) {   // one way in: Nexus's own page. The personal key was only for the versions before Nexus knew this program.
            h += "<p class=\"nxlead\">" + html_escape(loc.tr("nxa.lead")) + "</p>";
            h += "<div class=\"nxstep\">" + ico("globe") + "<div class=\"grow\"><div class=\"nxt\">" + html_escape(loc.tr(s.nexus_waiting ? "nxa.web.wait.title" : "nxa.web.title")) + "</div><p>" +
                 html_escape(loc.tr(s.nexus_waiting ? "nxa.web.wait" : "nxa.web")) + "</p></div></div>";
            if (!m.note.empty()) h += "<div class=\"nxerr\">" + notice("warn", "!", html_escape(m.note)) + "</div>";
            h += "<div class=\"nxsafe\">" + ico("lockbig") + "<div class=\"nxsafet\"><div class=\"nxt\">" + html_escape(loc.tr("nxa.web.safe.title")) + "</div>" + html_escape(loc.tr("nxa.web.safe")) + "</div></div>";
            if (s.nexus_waiting) return h + "<div class=\"mb\">" + btn("ghost", "nxssostop", "modal", html_escape(loc.tr("cancel"))) + "</div>";
            return h + "<div class=\"mb\">" + btn("ghost", "close", "modal", html_escape(loc.tr("close"))) + btn("primary", "nxsso", "modal", ico("globe") + html_escape(loc.tr("nxa.sso"))) + "</div>";
        }
        // Three steps, each one with its own control right under it, so nothing has to be matched up by eye.
        const auto step = [&](int n, const char* title, const char* body, const std::string& control) {
            return "<div class=\"nxstep\"><b class=\"num\">" + std::to_string(n) + "</b><div class=\"grow\"><div class=\"nxt\">" + html_escape(loc.tr(title)) + "</div><p>" + html_escape(loc.tr(body)) + "</p>" + control + "</div></div>";
        };
        h += "<p class=\"nxlead\">" + html_escape(loc.tr("nxa.lead") + " " + loc.tr("nxa.test")) + "</p>";
        h += step(1, "nxa.step1.title", "nxa.step1", "<div class=\"nxctl\">" + btn("sec", "nxkeypage", "modal", ico("globe") + html_escape(loc.tr("nxa.keys.open"))) + "</div>");
        h += step(2, "nxa.step2.title", "nxa.step2", {});
        std::string field = "<div class=\"nxfield\"><input type=\"password\" id=\"modal-input\" value=\"\" placeholder=\"" + html_escape(loc.tr("nxa.key.hint")) + "\" data-nav=\"modal\"/>" +
                            btn("sec", "nxpaste", "modal", html_escape(loc.tr("nxa.paste"))) + "</div>";
        if (!m.note.empty()) field += "<div class=\"nxerr\">" + notice("warn", "!", html_escape(m.note)) + "</div>";
        h += step(3, "nxa.step3.title", "nxa.step3", field);
        h += "<div class=\"nxsafe\">" + ico("lockbig") + "<div class=\"nxsafet\"><div class=\"nxt\">" + html_escape(loc.tr("nxa.safe.title")) + "</div>" + html_escape(loc.tr("nxa.safe")) + "</div></div>";
        return h + "<div class=\"mb\">" + btn("ghost", "close", "modal", html_escape(loc.tr("close"))) + btn("primary", "nxlogingo", "modal", ico("check") + html_escape(loc.tr("nxa.signin"))) + "</div>";
    }
    // the nxm:// handler: only for this Windows user, only when asked, and reversible here
    h += "<div class=\"divider\"></div><div class=\"sect\">" + html_escape_up(loc.tr("nxh.title")) + "</div>";
    if (!a.handler_supported) {
        h += "<p class=\"small muted\">" + html_escape(loc.tr("nxh.unsupported")) + "</p>";
    } else if (a.handler_ours) {
        h += "<div class=\"state tight\">" + ico("check") + "<span>" + html_escape(loc.tr("nxh.on")) + "</span></div><div class=\"sbtns tight\">" + btn("small", "nxhandler|off", "modal", html_escape(loc.tr("nxh.stop"))) + "</div>";
    } else {
        h += handler_warning_html(a, loc);
        if (!a.handler_registered) h += "<p class=\"small muted\">" + html_escape(loc.tr("nxh.off")) + "</p>";
        h += "<div class=\"sbtns tight\">" + btn("small", "nxhandler|on", "modal", html_escape(loc.tr("nxh.use"))) + "</div>";
    }
    h += "<p class=\"small muted\">" + html_escape(loc.tr("nxh.note")) + "</p>";
    std::string buttons = btn("ghost", "close", "modal", html_escape(loc.tr("close")));
    buttons += btn("danger", "nxlogout", "modal", html_escape(loc.tr("nxa.signout")));
    return h + "<div class=\"mb\">" + buttons + "</div>";
}

std::string catalog_modal_html(const AppState& s, const Localizer& loc) {
    const Modal& m = s.modal;
    switch (m.kind) {
        case ModalKind::CatalogOptions: {
            const CatalogRow* c = find_catalog_row(s.ex, m.arg);
            if (!c) return {};
            std::string h = "<h3>" + html_escape(loc.tr("ex.opt.title", {std::to_string(main_variants(*c))})) + "</h3><p>" + loc.tr("ex.opt.body", {html_escape(display_name(loc, c->name))}) + "</p>";
            h += variant_picker(s, loc, *c, false);
            return h + foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("primary", "cinstgo|" + c->id, "modal", ico("down") + html_escape(install_button_label(s, loc, *c))));
        }
        case ModalKind::Unverified:
            return "<h3>" + html_escape(loc.tr("unv.title")) + "</h3><p>" + loc.tr("unv.body", {html_escape(m.install_name)}) + "</p><p class=\"small muted\">" + html_escape(loc.tr("unv.note")) + "</p>" +
                   foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("danger", "unvgo", "modal", html_escape(loc.tr("unv.go"))));
        case ModalKind::CatalogSources: {
            std::string h = "<h3>" + html_escape(loc.tr("csrc.title")) + "</h3><p>" + html_escape(loc.tr("csrc.body")) + "</p><div class=\"srclist\">";
            h += "<div class=\"srcrow\"><span class=\"dot\"></span><span class=\"fp\">" + html_escape(loc.tr("csrc.builtin")) + "</span></div>";
            for (size_t i = 0; i < s.ex.sources.size(); ++i) {
                const auto& src = s.ex.sources[i];
                std::string status;
                for (const auto& st : s.ex.view.sources)
                    if (st.url == src.url) status = st.ok ? (st.stale ? loc.tr("csrc.stale") : loc.tr("csrc.ok", {std::to_string(st.entries)})) : loc.tr("csrc.fail");
                h += std::string("<div class=\"srcrow\"><span class=\"switch") + (src.enabled ? " on" : "") + "\" data-act=\"srctog|" + std::to_string(i) + "\" data-nav=\"modal\"><span class=\"knob\"></span></span><span class=\"fp\">" +
                     html_escape(src.url) + "</span><span class=\"muted small\">" + html_escape(status) + "</span><span class=\"jb\" data-act=\"srcrm|" + std::to_string(i) + "\" data-nav=\"modal\" title=\"" + html_escape(loc.tr("csrc.remove")) + "\">×</span></div>";
            }
            h += "</div>";
            if (!m.note.empty()) h += notice("warn", "!", html_escape(m.note));
            h += "<input type=\"text\" id=\"modal-input\" value=\"" + html_escape(m.input) + "\" placeholder=\"" + html_escape(loc.tr("csrc.add.hint")) + "\" data-nav=\"modal\"/>";
            return h + "<p class=\"small muted\">" + html_escape(loc.tr("csrc.note")) + "</p>" +
                   foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("", "srcadd", "modal", ico("plus") + html_escape(loc.tr("csrc.add"))) + btn("primary", "srcsave", "modal", html_escape(loc.tr("csrc.save"))));
        }
        case ModalKind::NexusLogin: return nexus_login_modal(s, loc);
        case ModalKind::NexusSite: {
            const bool button = m.pick == 1;
            std::string h = "<h3>" + html_escape(loc.tr("nxs.title")) + "</h3><p>" + html_names(loc.tr(button ? "nxs.body.button" : "nxs.body.manual", {mod_name(m.install_name)})) + "</p>";
            h += "<p class=\"small muted\">" + html_escape(loc.tr("nxs.note")) + "</p>";
            if (button && !s.nexus.handler_ours)
                h += handler_warning_html(s.nexus, loc) + "<p class=\"small\">" + html_escape(loc.tr("nxs.handler.ask")) + "</p><div class=\"sbtns tight\">" + btn("small", "nxhandler|on|keep", "modal", html_escape(loc.tr("nx.handler.use"))) + "</div>";
            else if (button)
                h += "<div class=\"state tight\">" + ico("check") + "<span>" + html_escape(loc.tr("nxh.on")) + "</span></div>";
            std::string buttons = btn("ghost", "close", "modal", html_escape(loc.tr("cancel")));
            if (!button) buttons += btn("", "nxinstfile", "modal", ico("plus") + html_escape(loc.tr("nx.install_file")));
            buttons += btn("primary", "nxsiteopen|" + m.arg, "modal", ico("globe") + html_escape(loc.tr("nx.page.open")));
            return h + foot(buttons);
        }
        case ModalKind::NxmConfirm: {
            const bool replaces = !m.parent.empty();
            std::string h = "<h3>" + html_escape(loc.tr("nxm.title")) + "</h3><p>" + html_escape(loc.tr("nxm.body")) + "</p>";
            h += "<p><b>" + html_escape(m.install_name) + "</b></p><p class=\"small muted\">" + html_escape(loc.tr("nxm.file", {m.input})) + "</p>";
            if (replaces) h += notice("warn", "!", html_names(loc.tr("nxm.replaces", {mod_name(m.parent)})));
            h += "<p class=\"small\">" + html_escape(loc.tr("nxm.note")) + "</p>";
            // Cancel comes first, so it is what the focus starts on
            return h + foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("primary", "nxmok", "modal", ico("down") + html_escape(loc.tr(replaces ? "nxm.replace" : "nxm.install"))));
        }
        case ModalKind::NexusLink: {
            std::string h = "<h3>" + html_escape(loc.tr("nxl.title")) + "</h3><p>" + html_names(loc.tr("nxl.body", {mod_name(m.arg)})) + "</p>";
            if (!m.note.empty()) h += notice("warn", "!", html_escape(m.note));
            h += "<input type=\"text\" id=\"modal-input\" value=\"" + html_escape(m.input) + "\" placeholder=\"nexusmods.com/demonssouls/mods/...\" data-nav=\"modal\"/>";
            return h + "<p class=\"small muted\">" + html_escape(loc.tr("nxl.note")) + "</p>" +
                   foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("primary", "nxlinkgo", "modal", ico("check") + html_escape(loc.tr("nxl.go"))));
        }
        default: return {};
    }
}

}  // namespace desmm::ui
