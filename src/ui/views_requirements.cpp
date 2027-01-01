// SPDX-License-Identifier: MIT
#include "ui/views_requirements.hpp"

#include <algorithm>
#include <cstdlib>

#include "desmm/catalog.hpp"

#include "ui/views.hpp"
#include "ui/views_catalog.hpp"
#include "ui/views_detail.hpp"

namespace desmm::ui {

/// What became of the downloaded file, in bold after the reason of a failure.
std::string detail::file_fate(const Localizer& loc, const std::string& fate) {
    const char* key = fate == "skip" ? "fail.file.skip" : fate == "deleted" ? "fail.file.gone" : fate == "refetch" ? "fail.file.refetch" : fate == "kept" || fate == "ask" ? "fail.file.ask" : nullptr;
    return key ? " <b>" + html_escape(loc.tr(key)) + "</b>" : std::string();
}

using detail::btn;
using detail::ico;
using detail::notice;
using detail::plural;

namespace {

std::string t(const Localizer& loc, const std::string& key) { return html_escape(loc.tr(key)); }

std::string name_of(const Localizer& loc, const ReqItem& i) {
    return html_escape(i.name.empty() ? loc.tr("nxw.unnamed", {std::to_string(i.mod_id)}) : display_name(loc, i.name));
}

// one line of a list: the number (or nothing), the name, the state on the right. Every text is in its own element.
std::string row(const std::string& n, const std::string& name, const std::string& state, const char* tone) {
    return "<div class=\"qrow\"><div class=\"qn\">" + n + "</div><div class=\"qname\">" + name + "</div><div class=\"qst " + tone + "\">" + state + "</div></div>";
}

std::string chosen_mark(const Localizer& loc, const char* key = "req.chosen") { return " <span class=\"qchosen\">(" + t(loc, key) + ")</span>"; }

std::string not_needed_text(const Localizer& loc, const ReqItem& i) {
    return t(loc, i.why == "manager" ? "req.not_needed_mm" : i.why == "ps3" ? "req.not_needed_ps3" : i.why == "tested" ? "req.not_needed_tested" : "req.not_needed");
}

/// "from outside Nexus": its author's link is on the mod's own page, never opened from here straight away
std::string external_text(const Localizer& loc, const ReqItem& i, bool button) {
    if (i.asked_by <= 0) return t(loc, "req.external");
    const std::string act = "reqpage|" + std::to_string(i.asked_by);
    if (button) return btn("small", act, "modal", t(loc, "req.external.link") + " " + ico("globe"));
    return t(loc, "req.external") + "<br/><span class=\"link ext\" data-act=\"" + act + "\" data-nav=\"side\">" + t(loc, "req.external.link") + " " + ico("globe") + "</span>";
}

std::string buttons(const std::string& inner) { return "<div class=\"mb\">" + inner + "</div>"; }

std::string needs_modal(const Localizer& loc, const ReqPlanUi& p, const std::string& go, const std::string& only, bool collection = false) {
    const bool several = p.steps.size() > 1;
    const size_t extra = size_t(std::count_if(p.steps.begin(), p.steps.end(), [](const ReqItem& i) { return !i.main; }));
    std::string h = "<h3>" + t(loc, collection ? "creq.title" : "req.title") + "</h3><p class=\"small muted\">" +
                    (!collection ? t(loc, "req.order") : extra ? html_escape(plural(loc, "creq.missing", extra)) + " " + t(loc, "req.order") : t(loc, "creq.by_hand")) + "</p><div class=\"qlist\">";
    int n = 0;
    bool likely = false, outside = false;
    for (const ReqItem& i : p.steps) {
        likely = likely || (i.likely && !i.main);
        std::string state;
        if (i.action == "enable") state = t(loc, "req.enable");
        else if (i.size) state = html_escape(human_size(i.size));
        h += row(std::to_string(++n), name_of(loc, i) + (i.main ? chosen_mark(loc, collection ? "creq.chosen" : "req.chosen") : std::string()), state, i.main ? "" : "warn");
    }
    for (const ReqItem& i : p.others) {
        if (i.main) continue;
        std::string state;
        const char* tone = "";
        if (i.action == "installed") state = t(loc, "req.installed"), tone = "ok";
        else if (i.action == "not_needed") state = not_needed_text(loc, i), tone = "info";
        else if (i.action == "mentioned") state = t(loc, "req.mentioned"), tone = "muted";
        else if (i.action == "external") state = external_text(loc, i, true), tone = "warn", outside = true;
        else state = t(loc, i.why == "other_game" ? "req.other_game" : "req.removed"), tone = "warn";
        h += row("", name_of(loc, i) + (i.action == "external" && i.asked_by > 0 ? "<div class=\"small warnc\">" + t(loc, "req.external") + "</div>" : std::string()), state, tone);
    }
    h += "</div>";
    if (outside) h += "<p class=\"small muted\">" + t(loc, "req.external.how") + "</p>";
    if (likely) h += "<p class=\"small muted\">" + t(loc, "req.likely") + "</p>";
    if (!p.complete) h += "<p class=\"small warnc\">" + t(loc, "req.incomplete") + "</p>";
    if (collection) {
        std::string b = extra ? btn("primary", go, "modal", t(loc, "req.install_all")) : std::string();
        b += btn(extra ? "sec" : "primary", only, "modal", t(loc, extra ? "creq.only" : "creq.install"));
        return h + buttons(b + btn("sec", "close", "modal", t(loc, "cancel")));
    }
    std::string b = btn("primary", go, "modal", t(loc, several ? "req.install_all" : "req.install_one"));
    if (several) b += btn("sec", only, "modal", t(loc, "req.only_this"));
    b += btn("sec", "close", "modal", t(loc, "cancel"));
    return h + buttons(b);
}

// a catalog entry's requirements, in the same shape
ReqPlanUi catalog_plan(const AppState& s, const CatalogRow& c) {
    ReqPlanUi p;
    for (size_t i = 0; i < c.requires_ids.size(); ++i) {
        const CatalogRow* r = find_catalog_row(s.ex, c.requires_ids[i]);
        ReqItem it;
        it.name = i < c.requires_names.size() ? c.requires_names[i] : c.requires_ids[i];
        it.size = r ? r->size : 0;
        const bool have = r && installed_row_of(s, *r);
        it.action = have ? "installed" : "install";
        (have ? p.others : p.steps).push_back(std::move(it));
    }
    ReqItem chosen;
    chosen.name = c.name;
    chosen.size = c.size;
    chosen.action = "install";
    chosen.main = true;
    p.steps.push_back(std::move(chosen));
    return p;
}

}  // namespace

bool detail::item_randomizer(const std::string& name) {
    const std::string n = fold_text(name);
    if (n.find("randomi") == std::string::npos) return false;
    for (const char* other : {"enem", "boss", "inimig", "chefe", "music"})
        if (n.find(other) != std::string::npos) return false;
    return true;
}

namespace {

std::string queue_rows(const Localizer& loc, const QueueUi& q, bool manual) {
    std::string h = "<div class=\"qlist\">";
    int n = 0;
    for (const QueueLine& l : q.lines) {
        std::string state;
        const char* tone = "muted";
        if (l.state == "done") state = t(loc, "queue.installed") + " " + ico("check"), tone = "ok";
        else if (l.state == "failed") state = t(loc, "nxw.row.failed"), tone = "err";
        else if (l.state == "skipped") state = t(loc, "queue.skipped");
        else if (l.state == "installing") state = t(loc, l.downloading ? "nxw.row.downloading" : "nxw.row.installing") + " \xC2\xB7 " + std::to_string(l.percent) + "%", tone = "warn";
        else if (l.state == "waiting" || l.state == "variant") state = t(loc, l.state == "variant" ? "queue.variant" : "queue.waiting_row"), tone = manual ? "warn" : "muted";
        else state = t(loc, "nxw.row.queued");
        h += row(std::to_string(++n), html_escape(display_name(loc, l.name)) + (l.chosen && q.lines.size() > 1 ? chosen_mark(loc) : std::string()), state, tone);
    }
    return h + "</div>";
}

std::string queue_count(const Localizer& loc, const QueueUi& q) { return plural(loc, "queue.done_of", size_t(q.total), {std::to_string(q.done)}); }

std::string queue_modal(const Localizer& loc, const QueueUi& q) {
    std::string h = "<h3>" + html_escape(plural(loc, "queue.title", size_t(std::max(1, q.total)))) + "</h3><p class=\"small muted\">" + html_escape(queue_count(loc, q)) + "</p>";
    h += queue_rows(loc, q, false);
    if (q.failed) {
        // the reason only in the window's language: the core's English sentence stays out of a PT-BR window
        std::string why = q.failed_error.message.empty() ? std::string() : error_text(loc, q.failed_error);
        if (loc.language() != "en" && !why.empty() && why.find(q.failed_error.message) != std::string::npos) why.clear();
        if (why.empty()) why = loc.tr("err.unknown", {std::to_string(q.failed_error.code)});   // there is always a reason to read
        const std::string fate = detail::file_fate(loc, q.total - q.done > 1 && (q.failed_file == "ask" || q.failed_file == "kept") ? "skip" : q.failed_file);
        h += notice("err", "!", "<div class=\"small\">" + detail::html_names(loc.tr("queue.failed", {detail::mod_name(q.failed_name)})) + (q.done > 0 ? " " + t(loc, "queue.failed.rest") : std::string()) +
                                "</div><div class=\"small whyl\"><b>" + t(loc, "queue.why") + "</b> " + html_escape(why) + "</div>" + (fate.empty() ? std::string() : "<div class=\"small whyl\">" + fate + "</div>"));
        const bool rnd = detail::item_randomizer(q.failed_name);
        if (rnd) h += notice("info", ico("shuffle"), t(loc, "fail.rnd"));
        std::string b = q.failed_final ? std::string() : btn(rnd ? "sec" : "primary", "reqretry", "modal", ico("refresh") + t(loc, "queue.retry"));
        if (q.total > 1 && !q.failed_main) b += btn("sec", "reqanyway", "modal", t(loc, "queue.anyway"));
        else if (q.failed_final && q.total - q.done > 1) b += btn(rnd ? "sec" : "primary", "reqskip", "modal", t(loc, "queue.skip"));   // the others of a collection go on
        const bool more = q.total - q.done > 1;   // the others still wait
        if (rnd) b = btn("primary", "reqrnd", "modal", ico("shuffle") + t(loc, "fail.rnd.go")) + b;
        const bool choose = !more && (q.failed_file == "kept" || q.failed_file == "ask");
        if (choose) b += btn("sec", "reqdel", "modal", ico("trash") + t(loc, "fail.file.delete")) + btn("sec", "reqkeep", "modal", ico("x") + t(loc, "fail.file.keep"));
        else b += btn(b.empty() ? "primary" : "sec", "reqcancel", "modal", t(loc, more || !q.failed_final ? "cancel" : "close"));
        return h + buttons(b);
    }
    int percent = 0;
    for (const QueueLine& l : q.lines) percent += l.state == "done" || l.state == "skipped" ? 100 : l.state == "installing" ? l.percent : 0;
    percent = q.lines.empty() ? 0 : percent / int(q.lines.size());
    h += "<div class=\"ubar\"><i style=\"width:" + std::to_string(std::clamp(percent, 0, 100)) + "%\"></i></div><p class=\"small muted\">" + t(loc, "queue.keep_using") + "</p>";
    return h + buttons(btn("sec", "reqbg", "modal", t(loc, "queue.background")) + btn("sec", "reqcancel", "modal", t(loc, "cancel")));
}

std::string manual_modal(const Localizer& loc, const QueueUi& q, const std::string& refused) {
    std::string h = "<h3>" + t(loc, "queue.manual_title") + "</h3><p class=\"small muted\">" + html_escape(plural(loc, "queue.title", size_t(std::max(1, q.total)))) + " \xC2\xB7 " +
                    html_escape(queue_count(loc, q)) + "</p>";
    h += queue_rows(loc, q, true);
    std::string body;
    if (!q.offered.empty()) {
        body = "<b>" + t(loc, "queue.offered") + "</b><br/>" + html_escape(q.offered.substr(q.offered.find_last_of("/\\") + 1));
    } else {
        body = "<b>" + t(loc, "queue.manual_head") + "</b><br/>" + t(loc, "queue.manual_why") + " " + loc.tr("queue.manual_click") + "<br/>" + t(loc, "queue.manual_then");
    }
    if (!refused.empty()) body += "<br/><span class=\"warnc\">" + html_escape(refused) + "</span>";
    else if (q.mismatch) body += "<br/><span class=\"warnc\">" + t(loc, "queue.mismatch") + "</span>";
    h += notice("warn", "!", "<span class=\"small\">" + body + "</span>");
    if (!q.file_name.empty())
        h += "<p class=\"small muted\">" + html_escape(loc.tr("queue.file", {q.file_name})) + (q.size ? " \xC2\xB7 " + html_escape(human_size(q.size)) : std::string()) + "</p>";
    std::string b = q.offered.empty() ? btn("primary", "reqreopen", "modal", t(loc, "queue.reopen")) : btn("primary", "requse", "modal", t(loc, "queue.use_it"));
    b += btn("sec", "reqchoose", "modal", t(loc, "queue.choose")) + btn("sec", "reqlater", "modal", t(loc, "queue.later"));
    return h + buttons(b);
}

}  // namespace

int64_t nexus_number(const CatalogRow& r) {
    if (r.nexus_mod_id > 0) return r.nexus_mod_id;
    return r.id.compare(0, 6, "nexus-") == 0 ? std::atoll(r.id.c_str() + 6) : 0;
}

std::optional<desmm::SoulbrandtCovers> covered_by_soulbrandt(const AppState& s, const CatalogRow& r) {
    const int64_t id = nexus_number(r);
    if (id <= 0) return std::nullopt;
    return desmm::soulbrandt_covers(desmm::RequirementData::builtin(), id, s.setup.version);
}

bool fully_covered(const AppState& s, const CatalogRow& r) {
    const auto c = covered_by_soulbrandt(s, r);
    return c && c->whole && c->confirmed;
}

std::string covered_box_html(const AppState& s, const Localizer& loc, const CatalogRow& r) {
    const auto c = covered_by_soulbrandt(s, r);
    if (!c) return {};
    const char* title = !c->confirmed ? "sb.likely" : c->whole ? "sb.title" : "sb.part";
    const std::string why = s.lang.compare(0, 2, "pt") == 0 ? c->pt : c->en;
    return "<div class=\"sbbox\"><b>" + t(loc, title) + "</b><br/>" + html_escape(why) + "</div>";
}

std::string needs_block_html(const AppState& s, const Localizer& loc, const CatalogRow& r) {
    std::string lines;
    auto line = [&](const std::string& name, const std::string& state, const char* tone) {
        lines += "<div class=\"nline\"><span>" + name + "</span> <span class=\"" + std::string(tone) + "\">" + state + "</span></div>";
    };
    const auto it = s.req.plans.find(r.id);
    if (it != s.req.plans.end()) {
        for (const ReqItem& i : it->second.steps)
            if (!i.main) line(name_of(loc, i), t(loc, i.action == "enable" ? "need.off" : "need.missing"), "warnc");
        for (const ReqItem& i : it->second.others) {
            if (i.main) continue;
            if (i.action == "installed") line(name_of(loc, i), ico("check"), "okc");
            else if (i.action == "not_needed") line(name_of(loc, i), not_needed_text(loc, i), "infoc");
            else if (i.action == "mentioned") line(name_of(loc, i), t(loc, "need.mentioned"), "muted");
            else if (i.action == "external") line(name_of(loc, i), external_text(loc, i, false), "warnc");
            else line(name_of(loc, i), t(loc, i.why == "other_game" ? "req.other_game" : "req.removed"), "warnc");
        }
    }
    if (lines.empty()) {
        if (it == s.req.plans.end() || !it->second.complete || !covered_by_soulbrandt(s, r)) return {};
        lines = "<div class=\"nline\"><span>" + t(loc, "need.none") + "</span></div>";
    }
    return "<div class=\"needs\"><div class=\"nk\">" + t(loc, "ex.kv.needs") + "</div><div class=\"nv\">" + lines + "</div></div>";
}

std::string missing_block_html(const Localizer& loc, const ModRow& m) {
    if (m.needs.empty()) return {};
    std::string what, lines;
    for (const NeedLine& n : m.needs) {
        const std::string name = html_escape(n.name.empty() ? loc.tr("nxw.unnamed", {std::to_string(n.mod_id)}) : n.name);
        if (n.state != "ok" && what.empty()) what = loc.tr(n.state == "off" ? "lib.off" : "lib.missing_one", {"<b>" + name + "</b>"});
        lines += "<div class=\"nline\"><span>" + name + "</span> <span class=\"" + std::string(n.state == "ok" ? "okc\">" + ico("check") : "warnc\">" + t(loc, n.state == "off" ? "need.off" : "need.missing")) + "</span></div>";
    }
    return notice("warn", "!", "<span class=\"small\"><b>" + t(loc, "lib.missing") + "</b><br/>" + what + "</span>") + btn("primary wide", "reqfix|" + m.name, "side", t(loc, "lib.install_missing")) +
           "<div class=\"needs\"><div class=\"nk\">" + t(loc, "ex.kv.needs") + "</div><div class=\"nv\">" + lines + "</div></div>";
}

bool plan_needs_question(const ReqPlanUi& p) {
    for (const ReqItem& i : p.steps)
        if (!i.main) return true;
    for (const ReqItem& i : p.others)
        if (!i.main && (i.action == "external" || i.action == "unavailable")) return true;
    return false;
}

std::string requirement_modal_html(const AppState& s, const Localizer& loc) {
    const Modal& m = s.modal;
    switch (m.kind) {
        case ModalKind::Needs: {
            const auto it = s.req.plans.find(m.arg);
            return it == s.req.plans.end() ? std::string() : needs_modal(loc, it->second, "reqall", "reqonly");
        }
        case ModalKind::CollectionNeeds: return needs_modal(loc, s.req.collection, "collall", "collonly", true);
        case ModalKind::Requirements: {
            const CatalogRow* c = find_catalog_row(s.ex, m.arg);
            return c ? needs_modal(loc, catalog_plan(s, *c), "creqgo|" + c->id, "creqonly|" + c->id) : std::string();
        }
        case ModalKind::Queue: return queue_modal(loc, s.req.queue);
        case ModalKind::QueueManual: return manual_modal(loc, s.req.queue, s.req.refused);
        default: return {};
    }
}

}  // namespace desmm::ui
