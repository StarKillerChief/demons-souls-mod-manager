// SPDX-License-Identifier: MIT
// The Explore tab (cards, filters, the side panel with the variation picker), the Collections tab and the modals that
// belong to them. Every visible text goes through the Localizer.
#include "ui/views_catalog.hpp"

#include <algorithm>
#include <ctime>
#include <cstdio>
#include <set>

#include "desmm/catalog.hpp"   // fold_text only: the same accent-blind search as the core
#include "ui/compat_ui.hpp"
#include "ui/views.hpp"
#include "ui/views_detail.hpp"

namespace desmm::ui {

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
    return nullptr;
}

CatalogRow* find_nexus_row(ExploreState& ex, const std::string& id) {
    for (auto& r : ex.nexus_rows)
        if (r.id == id) return &r;
    for (auto& r : ex.page_rows)
        if (r.id == id) return &r;
    return nullptr;
}

const ModRow* installed_row_of(const AppState& s, const CatalogRow& row) {
    for (const auto& m : s.lib.mods)
        if (!m.catalog.empty() && m.catalog == row.id && m.extra.empty()) return &m;
    for (const auto& m : s.lib.mods)
        if (m.name == row.folder_name && m.extra.empty()) return &m;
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

std::string install_done_html(const Localizer& loc, const ModRow& inst) {
    std::string h = "<div class=\"inst\"><div class=\"ibtn done\"><span class=\"il\">" + html_escape(upper_utf8(loc.tr("ex.installed"))) + "</span><span class=\"ic ic-check\"></span></div>";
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
    for (const auto& r : ex.nexus_rows) pool.push_back(&r);
    for (const CatalogRow* rp : pool) {
        const CatalogRow& r = *rp;
        if (r.hidden) continue;
        if (ex.ps3_only && compat_of_row(r).ps5) continue;
        if (ex.hide_programs && compat_of_row(r).needs_program) continue;
        if (!ex.category.empty() && r.category != ex.category) continue;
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
std::string pic_style(const CatalogRow& c) {
    std::string st = "background-color:" + hex6(c.swatch);
    if (!c.thumb.empty()) st += ";decorator:image(nxthumb-" + html_escape(c.thumb) + " cover)";
    return st;
}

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
        if (const ModRow* im = installed_row_of(s, c); im && !im->update.empty()) foot += btn("small", "upd|" + im->name, "cards", html_escape(loc.tr("ex.update")));
    } else if (cp.pre_block) {
        foot = "<span class=\"tag cf\">" + html_escape(loc.tr(cp.needs_program ? "ex.needs_program" : "compat.tag.block")) + "</span>";
    } else {
        std::string meta = size_text(c.size);
        if (c.downloads) meta += std::string(meta.empty() ? "" : " · ") + format_count(c.downloads, s.lang) + "↓";
        foot = "<span class=\"muted small\">" + html_escape(meta) + "</span>";
        if (!c.installable) foot += btn("small disabled", "", "cards", html_escape(loc.tr("soon")), true);
        else if (!nexus) foot += btn("small sec", "cinst|" + c.id, "cards", html_escape(loc.tr("ex.install")));
    }
    std::string badges = "<span class=\"src\">" + html_escape(c.source) + "</span>";
    const std::string badge = pick_text(c.badge, s.lang);
    if (!badge.empty()) badges += "<span class=\"feat\">" + html_escape(badge) + "</span>";
    if (plat == "maybe") badges += "<span class=\"feat vb\">" + html_escape(loc.tr("ex.maybe_ps5")) + "</span>";
    else if (plat == "ps5") badges += "<span class=\"feat vb\">" + html_escape(loc.tr("ex.ps5")) + "</span>";
    else if (main_variants(c) > 1 && !nexus) badges += "<span class=\"feat vb\">" + html_escape(loc.tr("ex.variants_n", {std::to_string(main_variants(c))})) + "</span>";
    std::string ca = html_escape(c.author) + " · " + html_escape(category_label(loc, c.category));
    const bool by_new = s.ex.sort == "recent" && !c.created.empty();
    const std::string when = format_date(by_new ? c.created : (c.updated.empty() ? c.created : c.updated), s.lang);
    if (!when.empty()) ca += " · " + html_escape(loc.tr(by_new ? "ex.published" : "ex.updated_on", {when}));
    if (c.online == "look") ca += " · <span class=\"okc\">" + html_escape(loc.tr("ex.online.short")) + "</span>";
    else if (c.online == "gameplay") ca += " · <span class=\"warnc\">" + html_escape(loc.tr("ex.offline.short")) + "</span>";
    return std::string("<div class=\"card") + (s.ex.sel == c.id ? " sel" : "") + "\" data-act=\"bsel|" + html_escape(c.id) + "\" data-nav=\"cards\" data-key=\"card|" + html_escape(c.id) + "\">" +
           "<div class=\"img\" style=\"" + pic_style(c) + "\">" + badges + "</div><div class=\"cb\"><div class=\"cn\">" + html_escape(c.name) + "</div><div class=\"ca\">" + ca + "</div><div class=\"cd\">" +
           html_escape(pick_text(c.description, s.lang)) + "</div><div class=\"cf\">" + foot + "</div></div></div>";
}

}  // namespace

std::string explore_grid_html(const AppState& s, const Localizer& loc) {
    const ExploreState& ex = s.ex;
    const bool nexus_wanted = ex.source != "github";
    if (!ex.loaded && !(nexus_wanted && !ex.nexus_rows.empty())) {
        if (ex.loading || ex.nexus_loading) return "<p class=\"muted exmsg\">" + html_escape(loc.tr("ex.loading")) + "</p>";
        return "<div class=\"exmsg\"><p>" + html_escape(loc.tr("ex.failed")) + "</p><div class=\"sbtns\">" + btn("primary", "cretry", "cards", ico("refresh") + html_escape(loc.tr("tryagain"))) + "</div></div>";
    }
    const auto rows = visible_catalog_rows(s);
    std::string h;
    for (const CatalogRow* r : rows) h += card_html(s, loc, *r);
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
std::string paragraphs(const std::string& text) {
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
std::string nexus_file_row(const AppState& s, const Localizer& loc, const CatalogRow& c, const CatalogVariantRow& v, bool blocked) {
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
    } else if (inst) {
        act = "<span class=\"state\">" + ico("check") + "<span>" + html_escape(loc.tr("ex.installed")) + "</span></span>";
        if (!inst->update.empty()) act += btn("small primary", "upd|" + inst->name, "side", html_escape(loc.tr("upd.to", {inst->update})));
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

std::string nexus_file_rows(const AppState& s, const Localizer& loc, const CatalogRow& c, bool blocked) {
    std::string h;
    if (main_variants(c) > 0) {
        h += "<div class=\"sect\">" + html_escape_up(loc.tr("nx.files.main")) + " <span class=\"muted\">· " + html_escape(loc.tr("nx.files.main_hint")) + "</span></div>";
        for (const auto& v : c.variants)
            if (!v.optional) h += nexus_file_row(s, loc, c, v, blocked);
    }
    if (extra_variants(c) > 0) {
        h += "<div class=\"sect\">" + html_escape_up(loc.tr("nx.files.extra")) + "</div>";
        for (const auto& v : c.variants)
            if (v.optional) h += nexus_file_row(s, loc, c, v, blocked);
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

std::string nexus_side_html(const AppState& s, const Localizer& loc, const CatalogRow& c) {
    const Job* job = catalog_job(s, c.id);
    const bool waiting = s.ex.waiting.count(c.id) > 0;
    const NexusAccount& nx = s.nexus;
    const CompatInfo& cp = compat_of_row(c);
    const bool open = s.ex.desc_open.count(c.id) > 0;
    const std::string desc = pick_text(c.description, s.lang);
    // 1 · small picture beside the title, "by Author ↗ · Page on Nexus ↗"
    std::string h = "<div class=\"phead\"><div class=\"pthumb\" style=\"" + pic_style(c) + "\"></div><div class=\"ptitle\"><h2 class=\"h20\">" + html_escape(c.name) + "</h2><div class=\"by\">" + html_escape(loc.tr("ex.by_pre")) +
                    " <span class=\"link ext\" data-act=\"nxauthor|" + html_escape(c.id) + "\" data-nav=\"side\">" + html_escape(c.author) + " " + ico("globe") + "</span> · <span class=\"link ext\" data-act=\"nxpage|" + html_escape(c.id) +
                    "\" data-nav=\"side\">" + html_escape(loc.tr("nx.page_on")) + " " + ico("globe") + "</span></div></div></div>";
    // 2 · short description, 2 lines + Read more
    h += "<div class=\"pdesc" + std::string(open ? " open" : "") + "\">" + html_escape(desc) + "</div>";
    if (desc.size() > 130 || !c.details.empty()) h += "<span class=\"link small\" data-act=\"descmore|" + html_escape(c.id) + "\" data-nav=\"side\">" + html_escape(loc.tr(open ? "ex.read_less" : "ex.read_more")) + " " + ico(open ? "tup" : "tdown") + "</span>";
    // 3 · what the analysis found (PS5 remake, a program the mod needs, ...): the same words as everywhere else
    h += compat_notices_html(loc, s.lang, cp);
    if (cp.pre_block && cp.find("despatcher"))
        h += "<div class=\"sect\">" + html_escape_up(loc.tr("ex.prog.needs")) + "</div><div class=\"reqrow\"><b>DeSPatcher (" + html_escape(loc.tr("ex.prog.external")) + ")</b> <span class=\"tag off\">" +
             html_escape(loc.tr("ex.prog.unsupported")) + "</span><div class=\"fd\">" + html_escape(loc.tr("ex.prog.detail")) + "</div></div>";
    const bool blocked = cp.pre_block;
    // 4 · the files (a download started for the whole page, e.g. from an nxm link, shows its progress first)
    if (job && job->key == c.id) h += install_progress_html(s, loc, *job, false);
    if (c.files_note == "signin") {
        h += notice("info", "i", "<span class=\"small\">" + html_escape(loc.tr("nx.files.signin")) + "</span>", btn("small primary", "nxlogin", "side", html_escape(loc.tr("nx.signin.btn"))));
    } else if (c.files_note.compare(0, 5, "error") == 0) {
        h += notice("warn", "!", "<span class=\"small\">" + html_escape(loc.tr("nx.files.error")) + "</span>", btn("small", "nxdetail|" + c.id, "side", ico("refresh") + html_escape(loc.tr("tryagain"))));
    } else if (!c.detail_loaded) {
        h += "<p class=\"muted small\">" + html_escape(loc.tr("nx.files.loading")) + "</p>";
    } else {
        if (!nx.signed_in) h += notice("info", "i", "<span class=\"small\">" + html_escape(loc.tr("nx.signin.hint")) + "</span>", btn("small primary", "nxlogin", "side", html_escape(loc.tr("nx.signin.to_install"))));
        h += nexus_file_rows(s, loc, c, blocked);
    }
    // 5 · actions
    if (waiting) {
        h += notice("info", "i", "<span class=\"small\">" + html_escape(loc.tr("nx.waiting")) + "</span>");
        h += "<div class=\"sbtns\">" + btn("small ghost", "nxwaitstop|" + c.id, "side", html_escape(loc.tr("cancel"))) + "</div>";
    } else if (c.detail_loaded) {
        h += "<div class=\"sbtns pact\">";
        const auto rec = recommended_files(s, c);
        if (!blocked && nx.signed_in && !job && !rec.empty())
            h += btn("primary", "nxrec|" + c.id, "side", ico("down") + html_escape(loc.tr(rec.size() == 1 ? "nx.rec.one" : "nx.rec.n", {std::to_string(rec.size())})));
        h += btn("sec", "nxpage|" + c.id, "side", ico("globe") + html_escape(loc.tr("nx.open_on")));
        if (nx.user_known && !nx.premium && !blocked) h += "<div class=\"muted small freenote\">" + html_escape(loc.tr(c.supports_manager ? "nx.free.note" : "nx.free.nomanager")) + "</div>";
        h += "</div>";
        if (installed_files(s, c) > 0) h += "<div class=\"sbtns\">" + btn("small sec", "viewlib|" + (installed_row_of(s, c) ? installed_row_of(s, c)->name : std::string()), "side", html_escape(loc.tr("ex.see_lib"))) + "</div>";
    }
    // 6 · the facts in a 3-column grid
    h += "<div class=\"kvg\">";
    h += kv_cell(loc.tr("kv.version"), html_escape(c.version.empty() ? "—" : c.version));
    h += kv_cell(loc.tr("ex.kv.size"), html_escape(c.size ? human_size(c.size) : "—"));
    h += kv_cell(loc.tr("nx.kv.downloads"), html_escape(c.downloads ? format_count(c.downloads, s.lang) : "—"));
    h += kv_cell(loc.tr("ex.kv.category"), html_escape(category_label(loc, c.category)));
    h += kv_cell(loc.tr("kv.online"), online_text(loc, c.online));
    h += kv_cell(loc.tr("nx.kv.updated"), html_escape(format_date(c.updated.empty() ? c.created : c.updated, s.lang).empty() ? "—" : format_date(c.updated.empty() ? c.created : c.updated, s.lang)));
    h += "</div>";
    // 7 · the long text
    if (!c.details.empty()) h += "<div class=\"sect\">" + html_escape_up(loc.tr("nx.about")) + "</div>" + paragraphs(c.details);
    return h;
}

std::string side_html(const AppState& s, const Localizer& loc, const CatalogRow& c) {
    if (c.nexus_mod_id > 0) return nexus_side_html(s, loc, c);   // a mod found on Nexus; a catalog entry that points at Nexus uses the generic panel
    const ModRow* inst = installed_row_of(s, c);
    const Job* job = catalog_job(s, c.id);
    std::string h = "<div class=\"pic\" style=\"background-color:" + hex6(c.swatch) + "\"></div><h2>" + html_escape(c.name) + "</h2>";
    h += "<div class=\"by\">" + html_escape(loc.tr("ex.by", {c.author})) + " · " + html_escape(c.source) + (c.kind == "nexus" ? " · nexusmods.com" : "") + "</div>";
    h += "<p>" + html_escape(pick_text(c.description, s.lang)) + "</p>";
    h += "<div class=\"kv\">";
    if (!c.version.empty()) h += "<div>" + html_escape(loc.tr("kv.version")) + "</div><div>" + html_escape(c.version) + "</div>";
    if (c.size) h += "<div>" + html_escape(loc.tr("ex.kv.size")) + "</div><div>" + html_escape(human_size(c.size)) + "</div>";
    h += "<div>" + html_escape(loc.tr("ex.kv.category")) + "</div><div>" + html_escape(category_label(loc, c.category)) + "</div>";
    h += "<div>" + html_escape(loc.tr("kv.online")) + "</div><div>" + online_text(loc, c.online) + "</div>";
    if (!c.requires_names.empty()) {
        std::string names;
        for (size_t i = 0; i < c.requires_names.size(); ++i) names += (i ? ", " : "") + c.requires_names[i];
        h += "<div>" + html_escape(loc.tr("ex.kv.needs")) + "</div><div>" + html_escape(loc.tr("ex.needs.value", {names})) + "</div>";
    }
    if (main_variants(c) > 1 || extra_variants(c) > 0) {
        std::string v = std::to_string(main_variants(c));
        if (extra_variants(c)) v += " + " + loc.tr("ex.extras_n", {std::to_string(extra_variants(c))});
        h += "<div>" + html_escape(loc.tr("ex.kv.variants")) + "</div><div>" + html_escape(v) + "</div>";
    }
    h += "</div>";

    if (c.generated) {
        h += notice("info", "i", "<span class=\"small\">" + loc.tr("ex.gen.note") + "</span>");
        if (c.id == "ptbr") h += notice("info", "i", "<span class=\"small\">" + loc.tr("ex.gen.standalone") + "</span>");
        if (!inst && !job)
            for (const auto& o : c.gen_options) {
                h += "<div class=\"sect\">" + html_escape_up(loc.tr("gen." + o.id + ".title")) + "</div><div class=\"sbtns\">";
                const std::string cur = option_choice(s.ex, c, o);
                for (const auto& ch : o.choices)
                    h += btn(std::string("small") + (cur == ch ? " primary" : ""), "copt|" + c.id + "|" + o.id + "|" + ch, "side", html_escape(loc.tr("gen." + o.id + "." + ch)));
                h += "</div>";
            }
    }

    if (job) {
        h += install_progress_html(s, loc, *job, c.generated);
    } else if (c.soon) {
        h += "<div class=\"sbtns\">" + btn("disabled", "", "side", html_escape(loc.tr("soon")), true) + "</div>";
    } else if (inst) {
        h += install_done_html(loc, *inst);
        h += "<div class=\"sbtns\">" + btn("small", "viewlib|" + inst->name, "side", html_escape(loc.tr("ex.see_lib")));
        if (!inst->update.empty()) h += btn("small primary", "upd|" + inst->name, "side", ico("down") + html_escape(loc.tr("upd.to", {inst->update})));
        h += "</div>";
    } else if (!c.installable) {
        if (!c.homepage.empty()) h += "<div class=\"sbtns\">" + btn("small", "curl|" + c.id, "side", html_escape(loc.tr("ex.page.open"))) + "</div>";
    } else {
        h += variant_picker(s, loc, c, true);
        const std::string failed = install_failed_html(s, loc, c, btn("primary", "cinstgo|" + c.id, "side", ico("refresh") + html_escape(loc.tr("tryagain"))));
        if (!failed.empty()) h += failed;
        else h += "<div class=\"sbtns\">" + btn("primary", "cinstgo|" + c.id, "side", ico("down") + html_escape(install_button_label(s, loc, c))) + "<span class=\"muted small enters\">" + html_escape(loc.tr("ex.enters")) + "</span></div>";
        if (c.kind == "nexus" && !c.homepage.empty()) h += "<div class=\"sbtns\">" + btn("small", "curl|" + c.id, "side", ico("folder") + html_escape(loc.tr("nx.page.open"))) + "</div>";
    }
    const std::string news = pick_text(c.changelog, s.lang);
    if (!news.empty()) h += "<div class=\"sect\">" + html_escape_up(loc.tr("ex.news")) + "</div><p class=\"small\">" + html_escape(news) + "</p>";
    return h;
}

}  // namespace

std::string catalog_page_html(const AppState& s, const Localizer& loc, const std::string& catalog_id) {
    const CatalogRow* r = find_catalog_row(s.ex, catalog_id);
    if (!r) return "<p class=\"muted small\">" + html_escape(loc.tr(s.ex.loading || s.ex.nexus_loading ? "page.loading" : "page.missing")) + "</p>";
    return side_html(s, loc, *r);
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
    h += "<div class=\"filters\"><div class=\"search\">" + ico("search") + "<input type=\"text\" id=\"q\" value=\"" + html_escape(ex.q) + "\" placeholder=\"" + html_escape(loc.tr("ex.search")) + "\" data-nav=\"filters\"/></div>";
    h += "<span class=\"seg\">";
    for (const char* k : {"popular", "recent", "updated"})
        h += std::string("<span class=\"segb") + (ex.sort == k ? " cur" : "") + "\" data-act=\"csort|" + k + "\" data-nav=\"filters\">" + html_escape(loc.tr(std::string("ex.sort.") + k)) + "</span>";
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
    h += "<div class=\"chips\">" + toggle("fps3", ex.ps3_only, loc.tr("ex.ps3only"), loc.tr("hint.fps3")) + toggle("fprog", ex.hide_programs, loc.tr("ex.hideprog"), loc.tr("hint.fprog"));
    h += "<span class=\"chip" + std::string(ex.category.empty() ? " cur" : "") + "\" data-act=\"ccat|\" data-nav=\"filters\">" + html_escape(loc.tr("ex.all")) + "</span>";
    for (const auto& c : cats)
        h += std::string("<span class=\"chip") + (ex.category == c ? " cur" : "") + "\" data-act=\"ccat|" + html_escape(c) + "\" data-nav=\"filters\">" + html_escape(category_label(loc, c)) + "</span>";
    h += "</div><div class=\"srcline muted small\">" + html_escape(loc.tr("ex.source_line")) + "</div>";
    h += "<div class=\"scroll\" id=\"listscroll\"><div class=\"grid\" id=\"catgrid\">" + explore_grid_html(s, loc) + "</div></div></div><div class=\"side\" id=\"sidescroll\">";
    const CatalogRow* sel = find_catalog_row(ex, ex.sel);
    if (!sel) {
        const auto rows = visible_catalog_rows(s);
        if (!rows.empty()) sel = rows.front();
    }
    if (sel) h += side_html(s, loc, *sel);
    return h + "</div></div>";
}

// --- collections ----------------------------------------------------------------------------------------------------

// About half of the code, cut at a dash (the ellipsis and the fade are drawn by code_preview_html).
std::string share_code_preview(const std::string& code) {
    const size_t want = std::max<size_t>(8, code.size() / 2);
    size_t cut = want;
    if (const size_t dash = code.find('-', want); dash != std::string::npos && dash - want < 6) cut = dash;
    std::string shown = code.substr(0, std::min(cut, code.size()));
    while (!shown.empty() && shown.back() == '-') shown.pop_back();
    return shown;
}

// The preview in lines of eight groups (so no line depends on the engine's wrapping); the last few characters fade out
// (flat colours with falling alpha, since the renderer draws no gradients) and an ellipsis says the code goes on.
std::string code_preview_html(const std::string& code) {
    const std::string shown = share_code_preview(code);
    std::vector<std::string> lines;
    std::string line;
    size_t groups = 0, start = 0;
    for (size_t i = 0; i <= shown.size(); ++i)
        if (i == shown.size() || shown[i] == '-') {
            line += shown.substr(start, i - start) + (i == shown.size() ? "" : "-");
            start = i + 1;
            if (++groups % 8 == 0 || i == shown.size()) {
                lines.push_back(line);
                line.clear();
            }
        }
    if (lines.empty()) lines.push_back(std::string());
    std::string h;
    for (size_t i = 0; i + 1 < lines.size(); ++i) h += "<div>" + html_escape(lines[i]) + "</div>";
    const std::string& last = lines.back();
    const size_t fade = std::min<size_t>(last.size(), 15);
    static const char* alphas[] = {"d0", "a8", "80", "58", "36"};
    h += "<div>" + html_escape(last.substr(0, last.size() - fade));
    for (size_t k = 0; k < 5; ++k) {
        const size_t from = fade * k / 5, to = fade * (k + 1) / 5;
        if (to > from) h += std::string("<span style=\"color:#e8c987") + alphas[k] + "\">" + html_escape(last.substr(last.size() - fade + from, to - from)) + "</span>";
    }
    h += "<span style=\"color:#e8c98730\">…</span></div>";
    return h;
}
std::string collections_html(const AppState& s, const Localizer& loc) {
    const CollectionsState& cs = s.coll;
    std::string h = "<div class=\"body\"><div class=\"main\"><div class=\"actions\">" + btn("", "cshare", "main", ico("flag") + html_escape(loc.tr("coll.share"))) +
                    btn("", "copen", "main", ico("plus") + html_escape(loc.tr("coll.open"))) + "</div>";
    h += "<div class=\"sect tight\">" + html_escape(loc.tr("coll.section")) + "</div>";
    h += "<p class=\"cp\">" + html_escape(loc.tr("coll.what")) + "</p><p class=\"cp\">" + html_escape(loc.tr("coll.how")) + "</p>";
    if (!cs.share_text.empty()) {
        if (!cs.share_code.empty()) {
            h += "<div class=\"codewrap\"><div class=\"codebox\" id=\"sharecode\" data-act=\"ccopy|box\" data-nav=\"main\" data-hint=\"" + html_escape(loc.tr("hint.ccopy")) + "\">" + code_preview_html(cs.share_code) + "</div>" +
                 btn(cs.copied_left > 0 ? "copybig done" : "copybig primary", "ccopy", "main", html_escape(loc.tr(cs.copied_left > 0 ? "coll.copied_btn" : "coll.copy"))) + "</div>";
            h += "<div class=\"muted small codehint\">" + html_escape(loc.tr("coll.code.hint", {std::to_string(cs.share_code.size())})) + "</div>";
        }
        else h += notice("info", "i", html_escape(loc.tr("coll.code.toobig")));
        h += "<div class=\"sbtns\">" + btn("small", "csave", "main", ico("down") + html_escape(loc.tr("coll.save"))) + "</div>";
        h += "<p class=\"small muted\">" + html_escape(loc.tr("coll.shared", {std::to_string(cs.share_mods)})) + "</p>";
    } else {
        h += "<div class=\"codebox empty\">" + html_escape(loc.tr("coll.code.empty")) + "</div>";
    }
    h += "<p class=\"small muted\">" + html_escape(loc.tr("coll.note1")) + "</p><p class=\"small muted\">" + html_escape(loc.tr("coll.note2")) + "</p>";
    h += "</div><div class=\"side\" id=\"sidescroll\"><div class=\"sect tight\">" + html_escape(loc.tr("coll.list")) + "</div>";
    if (!s.ex.loaded) h += "<p class=\"muted small\">" + html_escape(loc.tr(s.ex.loading ? "ex.loading" : "ex.failed")) + "</p>";
    else if (s.ex.view.collections.empty()) h += "<p class=\"muted small\">" + html_escape(loc.tr("coll.none")) + "</p>";
    for (size_t i = 0; i < s.ex.view.collections.size(); ++i) {
        const CollectionRow& c = s.ex.view.collections[i];
        h += "<div class=\"row col\"><div class=\"rinfo\"><div class=\"rname\">" + html_escape(c.name) + "</div><div class=\"rmeta\"><span>" + html_escape(loc.tr("coll.by", {c.author})) + " · " +
             html_escape(plural(loc, "coll.mods", c.items.size())) + "</span></div><div class=\"small cdesc\">" + html_escape(pick_text(c.description, s.lang)) + "</div><div class=\"rmeta ctags\">";
        for (const auto& it : c.items) {
            bool have = false;
            for (const auto& m : s.lib.mods) have = have || (!it.id.empty() && m.catalog == it.id) || m.name == it.name;
            h += std::string("<span class=\"tag") + (have ? " on" : "") + "\">" + html_escape(it.name) + "</span>";
        }
        h += "</div></div><div>" + btn("small primary", "cinstcoll|" + std::to_string(i), "side", ico("down") + html_escape(loc.tr("coll.install"))) + "</div></div>";
    }
    return h + "</div></div>";
}

// --- modals ---------------------------------------------------------------------------------------------------------

namespace {

std::string foot(const std::string& inner) { return "<div class=\"mb\">" + inner + "</div>"; }

std::string state_row(const Localizer& loc, const PlanRow& r, size_t index) {
    std::string mark, text, cls;
    if (r.state == "install") {
        mark = "+";
        cls = "w";
        text = loc.tr("coll.st.install");
    } else if (r.state == "present") {
        mark = "=";
        cls = "m";
        text = loc.tr("coll.st.present");
    } else if (r.state == "differs") {
        mark = "~";
        cls = "g";
        text = loc.tr("coll.st.differs", {r.installed_version, r.version});
    } else if (r.state == "page") {
        mark = "!";
        cls = "g";
        text = loc.tr("coll.st.page");
    } else if (r.state == "unavailable") {
        mark = "!";
        cls = "l";
        text = loc.tr("coll.st.unavailable");
    } else {
        mark = "?";
        cls = "l";
        text = loc.tr("coll.st.unknown");
    }
    std::string h = "<div><span class=\"" + cls + "\">" + html_escape(mark) + "</span><span class=\"fp\">" + html_escape(r.name) + (r.version.empty() ? "" : " <span class=\"muted\">" + html_escape(r.version) + "</span>") + "</span><span class=\"muted\">" + html_escape(text) + "</span>";
    if ((r.state == "unknown" || r.state == "unavailable" || r.state == "page") && !r.homepage.empty()) h += "<span class=\"link\" data-act=\"curlplan|" + std::to_string(index) + "\" data-nav=\"modal\">" + html_escape(loc.tr("coll.page")) + "</span>";
    return h + "</div>";
}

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
        h += notice("info", "i", "<span class=\"small\">" + html_escape(loc.tr("nxa.test")) + "</span>");
        int step_no = 0;
        for (const char* key : {"nxa.step1", "nxa.step2", "nxa.step3"})
            h += "<div class=\"nstep\"><b>" + std::to_string(++step_no) + "</b><span>" + html_escape(loc.tr(key)) + "</span></div>";
        h += "<div class=\"sbtns tight\">" + btn("sec", "nxkeypersonal", "modal", ico("globe") + html_escape(loc.tr("nxa.keys.personal"))) + btn("sec", "nxkeypage", "modal", ico("globe") + html_escape(loc.tr("nxa.keys.open"))) + "</div>";
        if (!m.note.empty()) h += notice("warn", "!", html_escape(m.note));
        h += "<div class=\"fieldlabel\">" + html_escape(loc.tr("nxa.key.label")) + "</div>";
        h += "<input type=\"password\" id=\"modal-input\" value=\"\" placeholder=\"" + html_escape(loc.tr("nxa.key.hint")) + "\" data-nav=\"modal\"/>";
        h += "<p class=\"small muted\">" + html_escape(loc.tr("nxa.safe")) + "</p>";
        if (a.sso_available) h += "<div class=\"sbtns tight\">" + btn("small", "nxsso", "modal", html_escape(loc.tr("nxa.sso"))) + "</div>";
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
    if (a.signed_in) buttons += btn("danger", "nxlogout", "modal", html_escape(loc.tr("nxa.signout")));
    else buttons += btn("primary", "nxlogingo", "modal", ico("check") + html_escape(loc.tr("nxa.signin")));
    return h + "<div class=\"mb\">" + buttons + "</div>";
}

std::string catalog_modal_html(const AppState& s, const Localizer& loc) {
    const Modal& m = s.modal;
    switch (m.kind) {
        case ModalKind::CatalogOptions: {
            const CatalogRow* c = find_catalog_row(s.ex, m.arg);
            if (!c) return {};
            std::string h = "<h3>" + html_escape(loc.tr("ex.opt.title", {std::to_string(main_variants(*c))})) + "</h3><p>" + loc.tr("ex.opt.body", {html_escape(c->name)}) + "</p>";
            h += variant_picker(s, loc, *c, false);
            return h + foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("primary", "cinstgo|" + c->id, "modal", ico("down") + html_escape(install_button_label(s, loc, *c))));
        }
        case ModalKind::Requirements: {
            const CatalogRow* c = find_catalog_row(s.ex, m.arg);
            if (!c) return {};
            uint64_t total = c->size;
            std::string names;
            for (size_t i = 0; i < c->requires_ids.size(); ++i) {
                names += (i ? ", " : "") + c->requires_names[i];
                if (const CatalogRow* r = find_catalog_row(s.ex, c->requires_ids[i])) total += r->size;
            }
            const std::string size = total ? " (" + human_size(total) + ")" : std::string();
            return "<h3>" + html_escape(loc.tr("req.title")) + "</h3><p>" + loc.tr("req.body", {html_escape(c->name), html_escape(names)}) + "</p><p class=\"small muted\">" + html_escape(loc.tr("req.note")) + "</p>" +
                   foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("primary", "creqgo|" + c->id, "modal", ico("down") + html_escape(loc.tr("req.go")) + html_escape(size)));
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
        case ModalKind::CollectionOpen: {
            std::string h = "<h3>" + html_escape(loc.tr("coll.open.title")) + "</h3><p>" + html_escape(loc.tr("coll.open.body")) + "</p>";
            if (!m.note.empty()) h += notice("warn", "!", html_escape(m.note));
            h += "<input type=\"text\" id=\"modal-input\" value=\"" + html_escape(m.input) + "\" data-nav=\"modal\"/>";
            return h + foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("", "copenfile", "modal", ico("folder") + html_escape(loc.tr("coll.open.file"))) + btn("primary", "copengo", "modal", html_escape(loc.tr("coll.open.go"))));
        }
        case ModalKind::CollectionPlan: {
            const PlanView& p = s.coll.plan;
            std::string h = "<h3>" + html_escape(loc.tr("coll.plan.title", {p.name})) + "</h3>";
            if (!p.author.empty()) h += "<div class=\"by\">" + html_escape(loc.tr("ex.by", {p.author})) + "</div>";
            h += "<p>" + html_escape(loc.tr("coll.plan.intro")) + "</p><div class=\"files modalfiles\">";
            size_t unknown = 0;
            for (size_t i = 0; i < p.rows.size(); ++i) {
                h += state_row(loc, p.rows[i], i);
                if (p.rows[i].state == "unknown") ++unknown;
            }
            h += "</div>";
            if (unknown) h += notice("warn", "!", "<span class=\"small\">" + html_escape(plural(loc, "coll.plan.unknown", unknown)) + "</span>");
            const std::string go = p.to_install > 0 ? loc.tr("coll.plan.go", {std::to_string(p.to_install)}) : loc.tr("coll.plan.apply");
            return h + "<p class=\"small muted\">" + html_escape(loc.tr("coll.plan.undo")) + "</p>" + foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("primary", "cplango", "modal", ico("down") + html_escape(go)));
        }
        case ModalKind::NexusLogin: return nexus_login_modal(s, loc);
        case ModalKind::NexusSite: {
            const bool button = m.pick == 1;
            std::string h = "<h3>" + html_escape(loc.tr("nxs.title")) + "</h3><p>" + html_escape(loc.tr(button ? "nxs.body.button" : "nxs.body.manual", {m.install_name})) + "</p>";
            h += "<p class=\"small muted\">" + html_escape(loc.tr("nxs.note")) + "</p>";
            if (button && !s.nexus.handler_ours)
                h += handler_warning_html(s.nexus, loc) + "<p class=\"small\">" + html_escape(loc.tr("nxs.handler.ask")) + "</p><div class=\"sbtns tight\">" + btn("small", "nxhandler|on|keep", "modal", html_escape(loc.tr("nx.handler.use"))) + "</div>";
            else if (button)
                h += "<div class=\"state tight\">" + ico("check") + "<span>" + html_escape(loc.tr("nxh.on")) + "</span></div>";
            std::string buttons = btn("ghost", "close", "modal", html_escape(loc.tr("cancel")));
            if (!button) buttons += btn("", "nxinstfile", "modal", ico("plus") + html_escape(loc.tr("nx.install_file")));
            buttons += btn("primary", "nxsiteopen|" + m.arg, "modal", ico("folder") + html_escape(loc.tr("nx.page.open")));
            return h + foot(buttons);
        }
        case ModalKind::NexusLink: {
            std::string h = "<h3>" + html_escape(loc.tr("nxl.title")) + "</h3><p>" + loc.tr("nxl.body", {html_escape(m.arg)}) + "</p>";
            if (!m.note.empty()) h += notice("warn", "!", html_escape(m.note));
            h += "<input type=\"text\" id=\"modal-input\" value=\"" + html_escape(m.input) + "\" placeholder=\"nexusmods.com/demonssouls/mods/...\" data-nav=\"modal\"/>";
            return h + "<p class=\"small muted\">" + html_escape(loc.tr("nxl.note")) + "</p>" +
                   foot(btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))) + btn("primary", "nxlinkgo", "modal", ico("check") + html_escape(loc.tr("nxl.go"))));
        }
        default: return {};
    }
}

}  // namespace desmm::ui
