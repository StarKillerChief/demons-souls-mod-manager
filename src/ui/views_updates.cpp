// SPDX-License-Identifier: MIT
#include "ui/views_updates.hpp"
#include "ui/views_catalog.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "desmm/nexus.hpp"
#include "desmm/updates.hpp"
#include "desmm/version.hpp"
#include "ui/views.hpp"
#include "ui/views_detail.hpp"

namespace desmm::ui {

using detail::btn;
using detail::ico;

bool manager_update_available(const AppState& s) { return !s.upd.rel.manager_version.empty(); }

bool game_update_available(const AppState& s) {
    return !s.upd.rel.game_version.empty() && !s.program_version.empty() && is_newer_version(s.upd.rel.game_version, s.program_version);
}

bool game_untested(const AppState& s) { return updates::newer_than_tested(s.program_version); }

namespace {

/// The key or button that opens the update, for the device in use.
std::string update_glyph(const AppState& s) {
    if (s.prompt == "ps") return "<span class=\"ksel\">Select</span>";
    if (s.prompt == "xbox") return "<span class=\"kc\">View</span>";
    return "<span class=\"kc\">U</span>";
}

/// Soulbrandt's: the same button, held (Shift+U on the keyboard).
std::string game_glyph(const AppState& s, const Localizer& loc) {
    if (s.prompt == "ps" || s.prompt == "xbox") return "<span class=\"uhold\">" + html_escape(loc.tr("play.hold")) + "</span>" + update_glyph(s);
    return "<span class=\"kc\">Shift+U</span>";
}

std::string ubox(const std::string& kind, const std::string& title, const std::string& body) {
    return "<div class=\"ubox " + kind + "\"><div class=\"ubt\">" + title + "</div>" + (body.empty() ? std::string() : "<div>" + body + "</div>") + "</div>";
}

std::string link(const std::string& act, const std::string& nav, const std::string& text) {
    return "<span class=\"link\" data-act=\"" + act + "\" data-nav=\"" + nav + "\">" + html_escape(text) + "</span>";
}

std::string foot(const std::string& buttons, const std::string& right = {}) {
    return "<div class=\"mb\"><div class=\"mbl\">" + buttons + "<span class=\"sp\"></span>" + right + "</div></div>";
}

std::string mb_of(uint64_t bytes, uint64_t total) {
    if (total < (1u << 20)) return human_size(bytes);
    char b[32];
    std::snprintf(b, sizeof b, "%.0f", double(bytes) / double(1u << 20));
    return b;
}

bool portuguese(const Localizer& loc) { return loc.language().compare(0, 2, "pt") == 0; }

bool has_translation(const AppState& s) {
    return std::any_of(s.lib.mods.begin(), s.lib.mods.end(), [](const ModRow& m) { return m.name == "Tradu\xC3\xA7\xC3\xA3o PT-BR" || (m.generated && !m.made_by_manager); });
}

}  // namespace

std::string game_update_button(const AppState& s, const Localizer& loc) {
    return game_glyph(s, loc) + "<button class=\"btn small upb ghold\" data-act=\"gameupd\" data-nav=\"ctx\" data-hint=\"" + html_escape(loc.tr("up.game.hint", {s.program_version})) + "\"><span id=\"gamefill\"></span><span class=\"ul\">" + ico("update") + html_escape(loc.tr("up.game.btn", {s.upd.rel.game_version})) + "</span></button>";
}

std::string manager_update_button(const AppState& s, const Localizer& loc) {
    return update_glyph(s) + "<button class=\"btn small primary upb\" data-act=\"selfupd\" data-nav=\"ctx\" data-hint=\"" + html_escape(loc.tr("up.mm.hint", {s.upd.current})) + "\">" + ico("update") + html_escape(loc.tr("up.mm.btn", {s.upd.rel.manager_version})) + "</button>";
}

std::string update_modal_html(const AppState& s, const Localizer& loc) {
    const UpdatesState& u = s.upd;
    const std::string current = html_escape(u.current);
    if (s.modal.kind == ModalKind::SoulbrandtUpdate) {
        std::string h = "<h3>" + html_escape(loc.tr("up.game.title")) + "</h3><p class=\"usub\">" + html_escape(loc.tr("up.game.sub", {s.program_version, u.rel.game_version})) + "</p>";
        h += "<p>" + html_escape(loc.tr("up.game.body")) + "</p>";
        if (updates::newer_than_tested(u.rel.game_version)) h += ubox("warn", html_escape(loc.tr("up.game.untested.title")), html_escape(loc.tr("up.game.untested.body")));
        else h += ubox("ok", html_escape(loc.tr("up.game.tested")), "");
        if (has_translation(s)) h += "<p class=\"usub\">" + html_escape(loc.tr("up.game.ptbr")) + "</p>";
        return h + foot(btn("primary", "gameopen", "modal", html_escape(loc.tr("up.game.open"))) + btn("sec", "close", "modal", html_escape(loc.tr("up.later"))),
                        link("gamenotes", "modal", loc.tr("up.game.changes")));
    }
    if (s.modal.kind == ModalKind::SelfUpdate) {
        std::string h = "<h3>" + html_escape(loc.tr("up.mm.title")) + "</h3><p class=\"usub\">" + html_escape(loc.tr("up.mm.sub", {u.current, u.rel.manager_version, human_size(u.rel.manager_size)})) + "</p>";
        const auto& notes = portuguese(loc) ? (u.rel.notes_pt.empty() ? u.rel.notes_en : u.rel.notes_pt) : (u.rel.notes_en.empty() ? u.rel.notes_pt : u.rel.notes_en);
        if (!notes.empty()) {
            h += "<div class=\"unotes\">";
            for (size_t i = 0; i < notes.size() && i < 4; ++i) h += "<div class=\"un\"><span class=\"ub\">\xE2\x80\xA2</span><span>" + html_escape(notes[i]) + "</span></div>";
            h += "</div>";
        }
        h += "<p>" + html_escape(loc.tr("up.mm.ask")) + "</p><p class=\"usub\">" + html_escape(loc.tr("up.mm.keep")) + "</p>";
        return h + foot(btn("primary", "selfgo", "modal", html_escape(loc.tr("up.mm.reopen"))) + btn("sec", "close", "modal", html_escape(loc.tr("up.later"))),
                        link("selfnotes", "modal", loc.tr("up.mm.all")));
    }
    if (s.modal.kind == ModalKind::SelfUpdating) {
        std::string line;
        int pct = 0;
        if (u.phase == "download") {
            const uint64_t total = std::max<uint64_t>(1, u.total);
            pct = int(u.done * 100 / total);
            line = loc.tr("up.mm.downloading", {mb_of(u.done, total), human_size(total)});
        } else {
            pct = 100;
            line = loc.tr(u.phase == "extract" ? "up.mm.unpacking" : "up.mm.checking");
        }
        pct = std::clamp(pct, 0, 100);
        std::string h = "<h3>" + html_escape(loc.tr("up.mm.updating", {u.rel.manager_version})) + "</h3>";
        h += "<div class=\"ubar\"><i style=\"width:" + std::to_string(pct) + "%\"></i></div><div class=\"uline\"><span>" + html_escape(line) + "</span><span class=\"sp\"></span><span>" + std::to_string(pct) + "%</span></div>";
        h += "<p class=\"usub\">" + html_escape(loc.tr("up.mm.after", {u.current})) + "</p>";
        return h + foot(btn("sec", "selfcancel", "modal", html_escape(loc.tr("cancel"))));
    }
    if (s.modal.kind == ModalKind::SelfUpdateFailed) {
        const char* key = "up.fail.network";
        switch (u.fail) {
            case updates::Fail::Damaged:
            case updates::Fail::Size: key = "up.fail.damaged"; break;
            case updates::Fail::Space: key = "up.fail.space"; break;
            case updates::Fail::ReadOnly: key = "up.fail.readonly"; break;
            case updates::Fail::Package: key = "up.fail.package"; break;
            case updates::Fail::Busy: key = "up.fail.busy"; break;
            default: break;
        }
        std::string h = "<h3>" + html_escape(loc.tr("up.fail.title")) + "</h3><p>" + html_escape(loc.tr(key)) + "</p><p class=\"usub\">" + html_escape(loc.tr("up.fail.keep", {u.current})) + "</p>";
        const bool by_hand = u.fail == updates::Fail::ReadOnly || u.fail == updates::Fail::Package || u.fail == updates::Fail::Damaged;
        std::string buttons;
        if (by_hand) buttons += btn("primary", "selfpage", "modal", ico("globe") + html_escape(loc.tr("up.fail.page")));
        if (u.fail != updates::Fail::ReadOnly) buttons += btn(by_hand ? "sec" : "primary", "selfgo", "modal", ico("refresh") + html_escape(loc.tr("tryagain")));
        return h + foot(buttons + btn("sec", "close", "modal", html_escape(loc.tr("close"))));
    }
    return "";
}

std::string adapted_card_html(const AppState& s, const Localizer& loc, const ModRow& m) {
    if (!m.adapted || !game_untested(s)) return "";
    const std::string made_for = m.adapted_for.empty() ? updates::kSoulbrandtTested : m.adapted_for;
    std::string h = ubox("warn adcard", html_escape(loc.tr("up.adapted.title", {s.program_version})), html_escape(loc.tr("up.adapted.body", {made_for})));
    return h + btn("wide adreport", "report|" + m.name, "side", ico("flag") + html_escape(loc.tr("up.adapted.report")));
}

std::string untested_line_html(const AppState& s, const Localizer& loc) {
    if (!game_untested(s)) return "";
    return "<div class=\"untested\"><span>" + html_escape(loc.tr("up.untested.line", {s.program_version})) + "</span> " + link("report", "main", loc.tr("report")) + "</div>";
}

std::string coop_banner_html(const Localizer& loc, bool gameplay_on, size_t on, size_t total, const std::string& folder_glyph, bool reloaded, const std::string& reload_glyph) {
    // one card says both things: how many mods are on (large) and where they can be played together
    return "<div class=\"coopb" + std::string(gameplay_on ? " seam" : "") + "\"><div class=\"cbn\"><b>" + html_escape(loc.tr("count.big", {std::to_string(on), std::to_string(total)})) + "</b><span>" + html_escape(loc.tr("count.on")) +
           "</span></div><div class=\"cbt\"><div class=\"cbh\">" + html_escape(loc.tr("coop.title")) + "</div>" +
           (gameplay_on ? "<div class=\"cbd\">" + loc.tr("coop.body.off.short") + "</div>" : "<div class=\"cbd\"><span class=\"okc\">" + html_escape(loc.tr("coop.body.ok")) + "</span> " + loc.tr("coop.body") + "</div>") + "</div>" +
           "<div class=\"cbtns\">" + btn(reloaded ? "small sec relist done" : "small sec relist", "refreshlib", "main", reload_glyph + ico(reloaded ? "check" : "refresh") + "<span class=\"rll\">" + html_escape(loc.tr(reloaded ? "lib.reloaded" : "lib.reload")) + "</span>") +
           btn("small sec", "openmods", "main", folder_glyph + ico("folder") + "<span class=\"oml\">" + html_escape(loc.tr("foot.openmods")) + "</span><span class=\"oms\">" + html_escape(loc.tr("openmods.short")) + "</span>") + "</div></div>";
}

namespace {

std::string enc(const std::string& t) {   // one value of an address
    std::string o;
    for (unsigned char ch : t) {
        if (std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~') o += char(ch);
        else {
            char b[4];
            std::snprintf(b, sizeof b, "%%%02X", ch);
            o += b;
        }
    }
    return o;
}

std::string versions_text(const AppState& s, const Localizer& loc) {
    return "Demon's Souls Mod Manager: " + (s.upd.current.empty() ? std::string(DESMM_VERSION) : s.upd.current) + "\nSoulbrandt: " + (s.program_version.empty() ? loc.tr("kv.noversion") : s.program_version) + "\n";
}

}  // namespace

std::string mod_page_of(const ModRow& m) {
    const int64_t id = m.nexus_mod_id > 0 ? m.nexus_mod_id : m.catalog.compare(0, 6, "nexus-") == 0 ? std::atoll(m.catalog.c_str() + 6) : 0;
    if (id > 0) return nexus_mod_page(id);
    return m.page_url.compare(0, 8, "https://") == 0 ? m.page_url : std::string();
}

std::string library_page_of(const AppState& s, const ModRow& m) {
    if (const std::string page = mod_page_of(m); !page.empty()) return page;
    if (const CatalogRow* r = m.catalog.empty() ? nullptr : find_catalog_row(s.ex, m.catalog); r && r->homepage.compare(0, 8, "https://") == 0) return r->homepage;
    return m.catalog == "ptbr" ? "https://github.com/StarKillerChief/demons-souls-pt-br" : "";
}

std::string github_owner(const std::string& page) {
    const std::string head = "https://github.com/";
    if (page.compare(0, head.size(), head) != 0) return {};
    const std::string who = page.substr(head.size(), page.find('/', head.size()) - head.size());
    for (unsigned char c : who)
        if (!std::isalnum(c) && c != '-') return {};
    return who;
}

std::string author_message(const AppState& s, const Localizer& loc, const ModRow& m) {
    return "Mod: " + display_name(loc, m.name) + (m.version.empty() ? "" : " (" + m.version + ")") + "\n" + versions_text(s, loc) + "\n" + loc.tr("help.author.msg");
}

std::string build_request_url(const AppState& s, const Localizer& loc) {
    return "https://github.com/" + std::string(updates::kManagerRepo) + "/issues/new?title=" + enc(loc.tr("help.ask.title")) + "&body=" + enc(loc.tr("help.ask.msg") + "\n\n" + versions_text(s, loc));
}

std::string wrong_ps5_url(const AppState& s, const Localizer& loc, const CatalogRow& row) {
    return "https://github.com/" + std::string(updates::kManagerRepo) + "/issues/new?title=" + enc(loc.tr("ps3.wrong.title", {row.name})) + "&body=" +
           enc(loc.tr("ps3.wrong.body") + "\n\nMod: " + row.name + "\nNexus: " + nexus_mod_page(row.nexus_mod_id) + "\n" + versions_text(s, loc));
}

std::string report_crumbs_html(const AppState& s, const Localizer& loc) {
    const Modal& m = s.modal;
    std::string h = "<div class=\"crumbs\">";
    auto back = [&](const char* act, const char* key) {   // a step before this one: it goes back there
        h += std::string("<span class=\"link crumb\" data-act=\"") + act + "\" data-nav=\"modal\">" + html_escape(loc.tr(key)) + "</span><span class=\"csep\">\xE2\x80\xBA</span>";
    };
    back("help", "help.title");
    if (m.kind == ModalKind::HelpMods) return h + "<span class=\"here\">" + html_escape(loc.tr("crumb.mod")) + "</span></div>";
    if (m.install_name.empty()) h += "<span>" + html_escape(loc.tr("crumb.mm")) + "</span><span class=\"csep\">\xE2\x80\xBA</span>";
    else back("helpmods", "crumb.mod");
    return h + "<span class=\"here\">" + html_escape(loc.tr(m.arg.empty() ? "crumb.step1" : "crumb.step2")) + "</span></div>";
}

std::string help_modal_html(const AppState& s, const Localizer& loc) {
    if (s.modal.kind == ModalKind::Help) {
        auto option = [&](const char* act, const char* icon, const std::string& key) {
            return std::string("<div class=\"opt hopt\" data-act=\"") + act + "\" data-nav=\"modal\">" + ico(icon) + "<div><b>" + html_escape(loc.tr(key)) + "</b><div>" + html_escape(loc.tr(key + ".sub")) + "</div></div></div>";
        };
        return "<h3>" + html_escape(loc.tr("help.title")) + "</h3>" + option("report", "flag", "help.mm") + option("helpmods", "globe", "help.author") + option("helpask", "plus", "help.ask") +
               foot("", btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))));
    }
    std::string h = report_crumbs_html(s, loc) + "<h3>" + html_escape(loc.tr("help.mods.title")) + "</h3><p class=\"small\">" + html_escape(loc.tr("help.mods.body")) + "</p><div class=\"dlist\">";
    size_t n = 0;
    for (const auto& m : s.lib.mods) {
        if (m.made_by_manager || !m.extra.empty()) continue;
        ++n;
        const bool page = !mod_page_of(m).empty();
        // a mod we changed so it works here: its author did not write what runs, so the problem comes to us first
        const std::string act = m.adapted ? "report|" + m.name : page ? "helpmod|" + m.name : std::string();
        h += "<div class=\"drow" + std::string(act.empty() ? " bad" : "") + "\"" + (act.empty() ? "" : " data-act=\"" + html_escape(act) + "\" data-nav=\"modal\"") + "><div class=\"rinfo\"><div class=\"rname rn2\">" + html_escape(display_name(loc, m.name)) +
             "</div><div class=\"dst " + (act.empty() ? "warn" : "info") + "\">" + html_escape(loc.tr(m.adapted ? "help.mods.adapted" : page ? "help.mods.page" : "help.mods.nopage")) + "</div></div></div>";
    }
    if (!n) h += "<p class=\"muted small\">" + html_escape(loc.tr("help.mods.none")) + "</p>";
    return h + "</div>" + foot(btn("sec", "help", "modal", html_escape(loc.tr("help.back"))), btn("ghost", "close", "modal", html_escape(loc.tr("cancel"))));
}

Issue build_issue(const Localizer& loc, const IssueFacts& f) {
    // a name is data from a folder: one line, and short enough that the address stays usable
    auto line = [](std::string t) {
        for (char& c : t)
            if ((unsigned char)c < 32) c = ' ';
        if (t.size() > 100) {
            size_t n = 100;
            while (n && (static_cast<unsigned char>(t[n]) & 0xC0) == 0x80) --n;
            t.resize(n);
        }
        return t;
    };
    std::string body = "Demon's Souls Mod Manager: " + f.manager_version + "\nSoulbrandt: " + (f.game_version.empty() ? loc.tr("kv.noversion") : f.game_version) + "\n";
    if (!f.mod_name.empty()) {
        body += "Mod: " + line(f.mod_name) + (f.mod_version.empty() ? "" : " (" + line(f.mod_version) + ")") + "\n";
        if (f.nexus_mod_id > 0) body += "Nexus: " + nexus_mod_page(f.nexus_mod_id) + "\n";
    }
    body += "\n" + loc.tr("rep.issue.body", {f.report_file});
    const std::string title = f.mod_name.empty() ? loc.tr("rep.issue.title") : loc.tr("rep.issue.title.mod", {line(f.mod_name)});
    const std::string head = "https://github.com/" + std::string(updates::kManagerRepo) + "/issues/new?title=" + enc(title) + "&body=";
    auto url = [&](const std::string& text) { return head + enc(text); };

    const ReportSet& r = f.mods;
    Issue out;
    if (!r.any) {
        out.url = url(body);
        return out;
    }
    std::string section = "\n\n### " + loc.tr("rep.mods.head") + "\n" + loc.tr("rep.mods.on", {std::to_string(r.on)}) + "\n";
    if (!r.collection.empty()) section += loc.tr("rep.mods.coll", {line(r.collection)}) + "\n";
    std::string names;
    for (const auto& n : r.from_file) names += (names.empty() ? "" : ", ") + line(n);
    const std::string files = names.empty() ? std::string() : loc.tr("rep.mods.files", {names}) + "\n";
    if (!r.code.empty()) {
        const std::string whole = body + section + "\n```\n" + r.code + "\n```\n" + files;
        if (url(whole).size() <= kMaxIssueUrl) {
            out.url = url(whole);
            return out;
        }
    }
    // too long for the address (or for a code at all): the list travels on the clipboard and inside the .zip
    out.clipboard = r.code.empty() ? r.file_text : r.code;
    const std::string paste = "\n" + loc.tr("rep.mods.paste") + "\n\n```\n\n```\n";
    for (const std::string& text : {body + section + paste + files, body + section + paste, body + paste}) {
        out.url = url(text);
        if (out.url.size() <= kMaxIssueUrl) return out;
    }
    out.url = head + enc(loc.tr("rep.mods.paste"));
    return out;
}

std::string report_mods_html(const AppState& s, const Localizer& loc, bool full) {
    if (!s.rep.loaded) return "";
    const ReportSet& r = s.rep.mods;
    if (!r.any) return full ? "<p class=\"small muted\">" + html_escape(loc.tr("rep.mods.none")) + "</p>" : std::string();
    const std::string tick = "<div class=\"optrow rtick\" data-act=\"repinc\" data-nav=\"modal\"><span class=\"switch" + std::string(s.rep.include ? " on" : "") + "\"><span class=\"knob\"></span></span><div class=\"grow\">" +
                             html_escape(loc.tr("rep.mods.include")) + "</div></div>";
    if (!full) return tick;
    std::string h = "<div class=\"rmods\"><div class=\"rmh\">" + html_escape(loc.tr("rep.mods.title")) + "</div>";
    h += "<div class=\"rmn\">" + html_escape(r.collection.empty() ? loc.tr("rep.mods.made") : loc.tr("rep.mods.coll", {r.collection})) + "</div>";
    if (!r.code.empty()) h += "<div class=\"rmrow\"><div class=\"rmcode\">" + html_escape(r.code) + "</div>" + btn("small sec", "repcopycode", "modal", ico("copy") + html_escape(loc.tr("coll.copy"))) + "</div>";
    else h += "<div class=\"rmrow\"><div class=\"rmcode\">" + html_escape(loc.tr("rep.mods.toobig")) + "</div>" + btn("small sec", "repcopycode", "modal", ico("copy") + html_escape(loc.tr("rep.mods.copylist"))) + "</div>";
    h += "<div class=\"rmwhy\">" + html_escape(loc.tr("rep.mods.why")) + "</div></div>";
    return h + tick;
}

}  // namespace desmm::ui
