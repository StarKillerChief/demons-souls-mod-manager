// SPDX-License-Identifier: MIT
// What covers the whole window: the on-screen keyboard and the picture viewer; and the panel's gallery, which opens the viewer.
#include <algorithm>

#include "ui/views.hpp"
#include "ui/views_catalog.hpp"
#include "ui/views_detail.hpp"

namespace desmm::ui {

using namespace detail;

namespace {

std::string picture(const std::string& file, const char* fit) {
    return file.empty() ? std::string() : " style=\"decorator:image(nxthumb-" + html_escape(file) + " " + fit + " center center)\"";
}

/// The typed text around the caret: a long one shows the stretch the caret is in.
std::string typed(const OskState& k) {
    const size_t n = utf8_length(k.text);
    std::string before, after;
    size_t at = 0;
    const size_t from = k.caret > 46 ? k.caret - 46 : 0;
    for (size_t i = 0; i < k.text.size(); ++at) {
        size_t j = i + 1;
        while (j < k.text.size() && (static_cast<unsigned char>(k.text[j]) & 0xC0) == 0x80) ++j;
        std::string c = k.text.substr(i, j - i);
        if (c == "\n" || c == "\r" || c == "\t") c = " ";
        if (k.hidden()) c = "•";
        if (at >= from && at < from + 60) (at < k.caret ? before : after) += c;
        i = j;
    }
    return (from ? "…" : "") + html_escape(before) + "<span class=\"okcaret\"></span>" + html_escape(after) + (n > from + 60 ? "…" : "");
}

std::string strip_item(const AppState&, const MediaRow& m, int i, bool cur, const std::string& id, const std::string& more) {
    return std::string("<div class=\"gth") + (cur ? " cur" : "") + "\"" + picture(m.thumb, "cover") + " data-act=\"gpick|" + html_escape(id) + "|" + std::to_string(i) + "\">" +
           (more.empty() ? (m.video ? "<span class=\"gplay\">" + ico("play") + "</span>" : std::string()) : "<span class=\"gmore\">" + more + "</span>") + "</div>";
}

/// `slots` pictures of the strip, the current one always among them; the last says how many are left.
std::string strip(const AppState& s, const std::string& id, const MediaSet& g, int slots) {
    const int n = int(g.items.size());
    if (n < 2) return {};
    const int from = n <= slots ? 0 : std::clamp(g.at - (slots - 2), 0, n - slots);
    std::string h = "<div class=\"gstrip\">";
    for (int i = from; i < std::min(n, from + slots); ++i) {
        const int left = n - i;
        h += strip_item(s, g.items[size_t(i)], i, i == g.at, id, i == from + slots - 1 && left > 1 ? "+" + std::to_string(left) : std::string());
    }
    return h + "</div>";
}

}  // namespace

std::string view_osk(const AppState& s, const Localizer& loc) {
    const OskState& k = s.osk;
    if (!k.open) return {};
    std::string h = "<div class=\"okb\"><div class=\"okt\">" + html_escape(k.title) + "</div><div class=\"okl\"></div><div class=\"okf\"><div class=\"okv\">" + typed(k) + "</div>";
    if (k.limit) h += "<span class=\"okn\">" + std::to_string(utf8_length(k.text)) + " / " + std::to_string(k.limit) + "</span>";
    h += "<span class=\"okx" + std::string(k.text.empty() ? " off" : "") + "\" data-act=\"oskx\">" + ico("x") + "</span></div>";
    for (int r = 0; r < kOskRows; ++r) {
        h += "<div class=\"okr\">";
        for (int c = 0; c < kOskCols; ++c)
            h += std::string("<div class=\"okk") + (k.row == r && k.col == c ? " cur" : "") + "\" data-act=\"oskk|" + std::to_string(r) + "|" + std::to_string(c) + "\">" + html_escape(osk_key(k, r, c)) + "</div>";
        h += "</div>";
    }
    struct F { OskFn f; std::string label; };
    h += "<div class=\"okr okfs\">";
    for (const F& f : {F{OskFn::Shift, loc.tr("osk.shift")}, F{OskFn::Alt, loc.tr(k.symbols() ? "osk.symbols" : "osk.accents")}, F{OskFn::Space, loc.tr("osk.space")}, F{OskFn::Erase, loc.tr("osk.erase")},
                       F{OskFn::Back, loc.tr("osk.back")}, F{OskFn::Go, k.go}}) {
        const bool on = (f.f == OskFn::Shift && k.shift) || (f.f == OskFn::Alt && k.alt);
        h += "<div class=\"okk okfn fn" + std::to_string(int(f.f)) + (on ? " on" : "") + (f.f == OskFn::Go && !k.can_confirm() ? " off" : "") + (k.row == kOskRows && osk_fn_at(k.col) == f.f ? " cur" : "") +
             "\" data-act=\"oskf|" + std::to_string(int(f.f)) + "\">" + osk_fn_glyph(s, f.f) + "<span>" + html_escape(f.label) + "</span></div>";
    }
    return h + "</div><div class=\"okh\">" + html_escape(loc.tr("osk.hint")) + "</div></div>";
}

const MediaSet* media_of(const AppState& s, const std::string& id) {
    auto it = s.media.find(id);
    return it == s.media.end() || it->second.items.empty() ? nullptr : &it->second;
}

std::string media_key(const ModRow& m) { return m.catalog.empty() ? "mod:" + m.name : m.catalog; }

std::string shown_media(const AppState& s) {
    if (s.viewer.open) return s.viewer.id;
    if (s.screen == Screen::Explore) {
        const CatalogRow* r = explore_selected(s);
        return r ? r->id : std::string();
    }
    if (s.screen == Screen::Library && s.stab == "img")
        for (const auto& m : s.lib.mods)
            if (m.name == s.sel) return media_key(m);
    return {};
}

std::string gallery_html(const AppState& s, const Localizer& loc, const std::string& id) {
    const MediaSet* g = media_of(s, id);
    if (!g) return {};
    const int n = int(g->items.size()), at = std::clamp(g->at, 0, n - 1);
    const MediaRow& m = g->items[size_t(at)];
    const std::string place = std::to_string(at + 1), total = std::to_string(n), accept = accept_name(s, loc);
    const std::string hint = loc.tr(n == 1 ? (m.video ? "gal.hint.video1" : "gal.hint.photo1") : m.video ? "gal.hint.video" : "gal.hint.photo", {place, total, accept});
    std::string h = "<div class=\"gal\"><div class=\"gbig\"" + picture(m.full.empty() ? m.thumb : m.full, "cover") + " data-act=\"gopen|" + html_escape(id) + "\" data-nav=\"side\" data-key=\"side|photo\" data-hint=\"" + html_escape(hint) + "\">";
    if (m.video) h += "<span class=\"gplay big\">" + ico("play") + "</span>";
    if (n > 1) {
        h += std::string("<span class=\"garr l") + (at == 0 ? " off" : "") + "\" data-act=\"gstep|" + html_escape(id) + "|-1\">" + ico("tleft") + "</span><span class=\"garr r" + (at == n - 1 ? " off" : "") + "\" data-act=\"gstep|" + html_escape(id) +
             "|1\">" + ico("tright") + "</span><span class=\"gnum\">" + place + " / " + total + "</span>";
    }
    return h + "</div>" + strip(s, id, *g, 6) + "</div>";
}

std::string view_viewer(const AppState& s, const Localizer& loc) {
    if (!s.viewer.open) return {};
    const MediaSet* g = media_of(s, s.viewer.id);
    if (!g) return {};
    const int n = int(g->items.size()), at = std::clamp(g->at, 0, n - 1);
    const MediaRow& m = g->items[size_t(at)];
    std::string h = "<div class=\"vw\"><div class=\"vtop\"><span class=\"vt\">" + html_escape(s.viewer.title) + "</span><span class=\"vn\">" + html_escape(loc.tr(m.video ? "gal.video" : "gal.photo")) + " · " + std::to_string(at + 1) + " / " + std::to_string(n) + "</span><span class=\"vx\" data-act=\"vclose\">" + ico("x") + "</span></div>";
    h += std::string("<div class=\"vmid\"><span class=\"varr") + (at == 0 ? " off" : "") + "\" data-act=\"gstep|" + html_escape(s.viewer.id) + "|-1\">" + ico("tleft") + "</span>";
    h += "<div class=\"vpic\" id=\"vpic\"" + picture(m.full.empty() ? m.thumb : m.full, "contain") + (m.video && !s.viewer.failed ? " data-act=\"vplay\"" : "") + ">";
    if (m.video && !s.viewer.playing) {
        if (!s.viewer.failed) h += "<span class=\"gplay huge\">" + ico("play") + "</span>";
        else h += "<div class=\"vask\">" + btn("primary", "vopen", "viewer", ico("globe") + html_escape(loc.tr("gal.video.open"))) + "</div>";
        h += "<div class=\"vcap" + std::string(s.viewer.failed ? " warn" : "") + "\">" + html_escape(loc.tr(!s.viewer.failed ? "gal.video.cap" : s.viewer.refused ? "gal.video.refused" : "gal.video.failed", {accept_name(s, loc)})) + "</div>";
    }
    h += std::string("</div><span class=\"varr") + (at == n - 1 ? " off" : "") + "\" data-act=\"gstep|" + html_escape(s.viewer.id) + "|1\">" + ico("tright") + "</span></div>";
    return h + strip(s, s.viewer.id, *g, 9) + "</div>";
}

}  // namespace desmm::ui
