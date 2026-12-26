// SPDX-License-Identifier: MIT
#include "ui/views_random.hpp"

#include <algorithm>
#include <vector>

#include "desmm/randomizer.hpp"
#include "ui/views.hpp"
#include "ui/views_detail.hpp"

namespace desmm::ui {

using detail::btn;
using detail::ico;

namespace {

struct Part {
    unsigned bit;
    const char* key;
};
const Part kParts[] = {{kRandoMap, "map"}, {kRandoEnemies, "enemies"}, {kRandoBosses, "bosses"}, {kRandoShops, "shops"}, {kRandoKeys, "keys"}, {kRandoStart, "start"}};

std::string t(const Localizer& loc, const std::string& key) { return html_escape(loc.tr(key)); }

// "Mapa, inimigos, chefes e lojas": the parts that are shuffled, keys aside (they have their own line).
std::string parts_text(const Localizer& loc, unsigned options) {
    std::vector<std::string> words;
    for (const Part& p : kParts)
        if (p.bit != kRandoKeys && (options & p.bit)) words.push_back(loc.tr(std::string("rnd.word.") + p.key));
    if (words.empty()) return loc.tr("rnd.word.none");
    std::string out;
    for (size_t i = 0; i < words.size(); ++i) out += (i == 0 ? "" : i + 1 == words.size() ? " " + loc.tr("rnd.join_and") + " " : std::string(", ")) + words[i];
    if (!out.empty() && out[0] >= 'a' && out[0] <= 'z') out[0] = char(out[0] - 32);
    return out;
}

std::string card(const Localizer& loc, const char* kind, const std::string& title_key, const std::string& body_key) {
    return std::string("<div class=\"rcard ") + kind + "\"><b>" + t(loc, title_key) + "</b><br/>" + t(loc, body_key) + "</div>";
}

std::string joined(const std::vector<std::string>& names) {
    std::string out;
    for (size_t i = 0; i < names.size(); ++i) out += (i ? ", " : "") + detail::mod_name(names[i]);
    return out;
}

// "A" / "A and B" / "A, B and C", each name in bold. The sentence has one form for one mod and one for several.
std::string above_card(const Localizer& loc, const std::vector<std::string>& above) {
    if (above.empty()) return {};
    std::string names;
    for (size_t i = 0; i < above.size(); ++i) names += (i == 0 ? "" : i + 1 == above.size() ? loc.tr("rnd.join_and") : ", ") + std::string("<b>") + html_escape(above[i]) + "</b>";
    return "<div class=\"rcard warn\">" + detail::plural(loc, "rnd.above", above.size(), {names}) + "</div>";
}

std::string code_row(const Localizer& loc, const std::string& code, const char* nav) {
    return "<div class=\"rcoderow\"><div class=\"rcode\">" + html_escape(code) + "</div>" + btn(code.empty() || code == "-" ? "sec disabled" : "sec", "rndcopy|" + code, nav, t(loc, "rnd.copy"), code == "-") + "</div>";
}

std::string options_html(const AppState& s, const Localizer& loc) {
    const RandoUi& r = s.rando;
    const bool full = !r.custom && r.options == kRandoAll, light = !r.custom && r.options == kRandoLight, custom = !full && !light;
    std::string h = "<h3>Item Randomizer</h3><p class=\"small\">" + t(loc, "rnd.sub") + "</p><div class=\"rpres\">";
    auto preset = [&](const char* id, bool cur) {
        h += std::string("<div class=\"rpre") + (cur ? " cur" : "") + "\" data-act=\"rndpre|" + id + "\" data-nav=\"modal\" data-chain=\"rnd-" + id + "\"><b>" + t(loc, std::string("rnd.pre.") + id) +
             "</b><span>" + t(loc, std::string("rnd.pre.") + id + ".sub") + "</span></div>";
    };
    preset("light", light);
    preset("full", full);
    preset("custom", custom);
    h += "</div><div class=\"rcols\"><div class=\"rcol\"><div class=\"rh\">" + t(loc, "rnd.what") + "</div>";
    for (const Part& p : kParts) {
        const bool on = (r.options & p.bit) != 0;
        h += std::string("<div class=\"ropt") + (on ? " on" : "") + "\" data-act=\"rndopt|" + std::to_string(p.bit) + "\" data-nav=\"modal\" data-chain=\"rnd-left\"><span class=\"rbox\">" + (on ? ico("check") : std::string()) +
             "</span><div><b>" + t(loc, std::string("rnd.opt.") + p.key) + "</b><span>" + t(loc, std::string("rnd.opt.") + p.key + ".sub") + "</span></div></div>";
    }
    const std::string code = r.options ? rando_code_text({r.options, r.seed}) : std::string("-");
    h += "</div><div class=\"rcol\"><div class=\"rh\">" + t(loc, "rnd.code") + "</div>" + code_row(loc, code, "modal");
    h += "<div class=\"rbtns\">" + btn("sec", "rndnew", "modal", t(loc, "rnd.new")) + btn("sec", "rndpaste", "modal", t(loc, "rnd.paste")) + "</div>";
    h += "<div class=\"rsmall\">" + t(loc, "rnd.code.note") + "</div>";
    if (!s.modal.note.empty()) h += "<div class=\"rsmall warnc\">" + html_escape(s.modal.note) + "</div>";
    h += card(loc, "warn", "rnd.online.title", "rnd.online.body");
    h += card(loc, "info", "rnd.coop.title", "rnd.coop.body");
    h += card(loc, "warn", "rnd.newchar.title", (r.options & kRandoKeys) ? "rnd.newchar.keys" : "rnd.newchar.body");
    h += "</div></div>";
    h += "<div class=\"mb\">" + btn(r.options ? "primary" : "primary disabled", "rndgo", "modal", t(loc, "rnd.go"), !r.options) + btn("sec", "close", "modal", t(loc, "cancel")) + "</div>";
    return h;
}

std::string done_html(const AppState& s, const Localizer& loc) {
    auto code = rando_code_parse(s.modal.arg);
    const unsigned options = code.ok() ? code->options : 0;
    std::string h = "<h3>" + t(loc, "rnd.done.title") + "</h3><p class=\"small\">" + t(loc, s.modal.note.empty() ? "rnd.done.on" : s.modal.note) + "</p>" + code_row(loc, s.modal.arg, "modal");
    h += "<div class=\"kv rkv\"><div>" + t(loc, "rnd.kv.what") + "</div><div>" + html_escape(parts_text(loc, options)) + "</div><div>" + t(loc, "rnd.opt.keys") + "</div><div>" +
         t(loc, (options & kRandoKeys) ? "rnd.keys.moved" : "rnd.keys.same") + "</div></div>";
    std::vector<std::string> above, others;
    for (const ModRow& m : s.lib.mods)
        if (!m.rando_code.empty()) above = m.rando_above;
    for (const std::string& n : s.rando.others)
        if (std::find(above.begin(), above.end(), n) == above.end()) others.push_back(n);
    h += above_card(loc, above);
    if (!others.empty()) h += "<div class=\"rcard info\">" + detail::html_names(loc.tr("rnd.others", {joined(others)})) + "</div>";
    h += card(loc, "warn", "rnd.done.card.title", (options & kRandoKeys) ? "rnd.newchar.keys" : "rnd.done.card.body");
    h += "<div class=\"mb\">" + btn("primary", "close", "modal", t(loc, "close")) + btn("sec", "rndspoil", "modal", t(loc, "rnd.spoiler")) + "</div>";
    return h;
}

std::string spoiler_html(const AppState& s, const Localizer& loc) {
    std::string h = "<h3>" + t(loc, "rnd.spoil.title") + "</h3><p class=\"small\">" + t(loc, "rnd.spoil.sub") + "</p><div class=\"chips\">";
    for (const char* kind : {"key", "map", "enemy", "boss", "shop", "start"}) {
        size_t n = 0;
        for (const RandoRow& r : s.rando.spoiler) n += r.kind == kind ? 1 : 0;
        if (!n) continue;
        h += std::string("<span class=\"chip") + (s.modal.arg == kind ? " cur" : "") + "\" data-act=\"rndkind|" + kind + "\" data-nav=\"modal\">" + t(loc, std::string("rnd.kind.") + kind) + " (" + std::to_string(n) + ")</span>";
    }
    h += "</div>";
    size_t n = 0;
    for (const RandoRow& r : s.rando.spoiler) {
        if (r.kind != s.modal.arg) continue;
        std::string where = r.kind == "start" ? loc.tr("rnd.class." + r.where) : r.where;
        const std::string instead = loc.tr("rnd.instead", {r.before});
        h += "<div class=\"rsr\" data-act=\"rndnop\" data-nav=\"modal\" data-key=\"rsr|" + std::to_string(n++) + "\"><b>" + html_escape(r.item) + "</b><span>" + html_escape(where.empty() ? instead : where + " · " + instead) + "</span></div>";
    }
    h += "<div class=\"mb\">" + btn("primary", "close", "modal", t(loc, "close")) + "</div>";
    return h;
}

const ModRow* find(const AppState& s, const std::string& name) {
    for (const ModRow& m : s.lib.mods)
        if (m.name == name) return &m;
    return nullptr;
}

}  // namespace

bool random_moves_keys(const ModRow& m) {
    if (m.rando_code.empty()) return false;
    auto c = rando_code_parse(m.rando_code);
    return c.ok() && (c->options & kRandoKeys);
}

std::string random_remove_warning(const AppState& s, const Localizer& loc, const std::string& mod) {
    const ModRow* m = find(s, mod);
    return m && random_moves_keys(*m) ? "<p class=\"small warnc\">" + t(loc, "rnd.keys.warn") + "</p>" : std::string();
}

std::string random_modal_html(const AppState& s, const Localizer& loc) {
    if (s.modal.kind == ModalKind::RandoDone) return done_html(s, loc);
    if (s.modal.kind == ModalKind::RandoSpoiler) return spoiler_html(s, loc);
    return options_html(s, loc);
}

std::string random_side_html(const AppState&, const Localizer& loc, const ModRow& m) {
    auto c = rando_code_parse(m.rando_code);
    const unsigned options = c.ok() ? c->options : 0;
    std::string h = "<h2 class=\"h20\">Item Randomizer</h2><div class=\"by\">" + t(loc, "rnd.made") + "</div>";
    h += "<div class=\"rbtns\">" + btn("sec", "rnd", "side", t(loc, "rnd.change")) + btn("sec", "rndagain", "side", t(loc, "rnd.again")) + "</div>";
    h += code_row(loc, m.rando_code, "side");
    h += "<div class=\"kv rkv\"><div>" + t(loc, "rnd.kv.what") + "</div><div>" + html_escape(parts_text(loc, options)) + "</div>";
    if (options & kRandoKeys) h += "<div>" + t(loc, "rnd.opt.keys") + "</div><div>" + t(loc, "rnd.keys.moved") + "</div>";
    h += "<div>" + t(loc, "rnd.kv.server") + "</div><div><span class=\"warnc\">" + t(loc, "rnd.kv.server.v") + "</span></div>";
    h += "<div>Seamless co-op</div><div><span class=\"okc\">" + t(loc, "rnd.kv.coop.v") + "</span></div></div>";
    h += above_card(loc, m.rando_above);
    if (options & kRandoKeys) h += "<div class=\"rcard warn\">" + t(loc, "rnd.keys.warn") + "</div>";
    else h += "<div class=\"rcard info\">" + t(loc, "rnd.off.note") + "</div>";
    h += "<div class=\"rbtns\">" + btn("sec", "rndspoil", "side", t(loc, "rnd.spoiler")) + btn("sec danger", "rm|" + m.name, "side", ico("trash") + t(loc, "uninstall")) + "</div>";
    return h;
}

}  // namespace desmm::ui
