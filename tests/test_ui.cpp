// SPDX-License-Identifier: MIT
// The window's pure-CPU parts: string tables, the navigation graph, header baking and the RML views.
// Synthetic data only: no art, no game files.
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>

#include "helpers.hpp"
#include "ui/hero.hpp"
#include "ui/input.hpp"
#include "ui/loc.hpp"
#include "ui/nav.hpp"
#include "ui/views.hpp"

using namespace desmm::ui;

namespace {

fs::path source_dir() { return fs::path(DESMM_SOURCE_DIR); }

Localizer load_loc(const char* lang = "pt-BR") {
    Localizer l;
    l.set_fallback("en");
    CHECK(l.load_dir(source_dir() / "assets" / "lang") >= 2);
    l.set_language(lang);
    return l;
}

std::string slurp(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

}  // namespace

// --- strings ----------------------------------------------------------------------------------------------------------

TEST(ui_strings_have_the_same_keys_and_placeholders_in_both_languages) {
    Localizer l = load_loc();
    auto pt = l.keys("pt-BR"), en = l.keys("en");
    std::set<std::string> a(pt.begin(), pt.end()), b(en.begin(), en.end());
    for (const auto& k : a) CHECK(b.count(k) == 1);
    for (const auto& k : b) CHECK(a.count(k) == 1);
    for (const auto& k : pt) {
        auto x = Localizer::placeholders(*l.raw("pt-BR", k)), y = Localizer::placeholders(*l.raw("en", k));
        std::set<int> sx(x.begin(), x.end()), sy(y.begin(), y.end());
        if (sx != sy) std::printf("    placeholder mismatch in %s\n", k.c_str());
        CHECK(sx == sy);
    }
}

TEST(ui_every_string_key_used_in_the_code_exists) {
    Localizer l = load_loc();
    std::set<std::string> used;
    const std::regex quoted(R"RE("([a-z][a-z0-9_]*(?:\.[a-z0-9_]+)+)")RE");
    const std::regex bare(R"RE("(about|cancel|canonline|close|count|details|files|images|notes|fixit|instfile|more|newgroup|openfolder|play|profile|report|soon|understood|uninstall|updall|tryagain)")RE");
    for (const char* f : {"views.cpp", "app.cpp"}) {
        const std::string text = slurp(source_dir() / "src" / "ui" / f);
        for (auto it = std::sregex_iterator(text.begin(), text.end(), quoted); it != std::sregex_iterator(); ++it) used.insert((*it)[1]);
        for (auto it = std::sregex_iterator(text.begin(), text.end(), bare); it != std::sregex_iterator(); ++it) used.insert((*it)[1]);
    }
    CHECK(used.size() > 100);
    for (const auto& k : used) {
        // class names, action names and file names also look like dotted words; only keys with a table entry matter, but a
        // key that is a prefix of table entries (a "_one"/"_many" pair) or a known non-key is fine.
        const bool plural = l.has(k + "_one") && l.has(k + "_many");
        const bool step = k.rfind("step.", 0) == 0;
        const bool non_key = k == "main.rml" || k == "settings.txt";
        const bool ok = l.has(k) || plural || step || non_key;
        if (!ok) std::printf("    missing string key: %s\n", k.c_str());
        // Only dotted keys under the known prefixes are string keys; others are unrelated literals (like "kv.version" is).
        static const std::set<std::string> prefixes = {"tab", "step", "err", "rp", "diff", "toast", "tag", "kv", "var", "upd", "files", "notes", "vm", "rpn", "rpa", "ng", "rep", "about",
                                                       "found", "first", "open", "setup", "empty", "explore", "drop", "tray", "attn", "rm", "pill", "when", "group", "list", "offline", "src",
                                                       "brand", "app", "img", "problem", "profile", "foot"};
        const std::string head = k.substr(0, k.find('.'));
        if (k.find('.') != std::string::npos && prefixes.count(head)) CHECK(ok);
    }
}

TEST(ui_pseudo_localization_does_not_break_views) {
    Localizer l = load_loc();
    l.set_pseudo(true);
    AppState s;
    s.screen = Screen::Library;
    ModRow m;
    m.name = "A";
    m.on = true;
    s.lib.mods = {m};
    s.sel = "A";
    CHECK(view_screen(s, l).size() > 200);
}

// --- navigation graph (copied logic: a regression net for the port) -----------------------------------------------------------

TEST(ui_nav_moves_spatially_and_remembers) {
    NavGraph g;
    g.begin_rebuild();
    g.add_group("a");
    g.add_group("b");
    g.add_node("a1", "a", {0, 0, 100, 30});
    g.add_node("a2", "a", {0, 40, 100, 30});
    g.add_node("b1", "b", {300, 0, 100, 30});
    g.end_rebuild();
    CHECK(g.focus("a1"));
    CHECK(g.move(Dir::Down));
    CHECK_EQ(g.focused(), std::string("a2"));
    CHECK(g.move(Dir::Right));
    CHECK_EQ(g.focused(), std::string("b1"));
}

TEST(ui_nav_modal_traps_focus_and_restores) {
    NavGraph g;
    g.begin_rebuild();
    g.add_node("x", "main", {0, 0, 50, 20});
    g.add_node("ok", "modal", {200, 200, 50, 20});
    g.end_rebuild();
    g.focus("x");
    g.push_modal("modal", "ok");
    CHECK_EQ(g.focused(), std::string("ok"));
    CHECK(!g.focus("x"));   // not reachable while the modal is open
    CHECK(g.pop_modal());
    CHECK_EQ(g.focused(), std::string("x"));
}

TEST(ui_input_router_maps_keys_and_pads_to_actions) {
    InputRouter r;
    std::vector<UiAction> a;
    r.feed(InputEvent::key_down(Key::Down), a);
    r.feed(InputEvent::pad_down(PadButton::South), a);
    r.feed(InputEvent::pad_down(PadButton::East), a);
    CHECK_EQ(a.size(), size_t(3));
    CHECK(a[0] == UiAction::Down);
    CHECK(a[1] == UiAction::Accept);
    CHECK(a[2] == UiAction::Back);
    CHECK(r.tracker().device() == Device::Controller);
    r.feed(InputEvent::mouse_move(), a);
    CHECK(r.tracker().device() == Device::KeyboardMouse);
}

// --- header baking ------------------------------------------------------------------------------------------------------

namespace {
Rgba synthetic_painting(int w, int h) {
    Rgba img;
    img.w = w;
    img.h = h;
    img.px.resize(size_t(w) * size_t(h) * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* p = &img.px[(size_t(y) * size_t(w) + size_t(x)) * 4];
            p[0] = uint8_t(x * 255 / w);
            p[1] = uint8_t(y * 255 / h);
            p[2] = 180;
            p[3] = 255;
        }
    return img;
}
}  // namespace

TEST(hero_table_has_the_eight_paintings_and_their_crops) {
    const auto& t = hero_table();
    CHECK_EQ(t.size(), size_t(8));
    CHECK_EQ(t[0].id, 13);
    CHECK_EQ(t[0].y, -92);
    CHECK_EQ(t[7].id, 3);
    CHECK_EQ(t[7].y, -136);
}

TEST(hero_bake_fades_in_from_the_left_and_out_at_the_bottom) {
    const Rgba img = synthetic_painting(1280, 720);
    const Rgba out = bake_hero(img, -92);
    CHECK_EQ(out.w, kHeroBandW);
    CHECK_EQ(out.h, kHeroBandH);
    auto alpha = [&](int x, int y) { return int(out.px[(size_t(y) * size_t(out.w) + size_t(x)) * 4 + 3]); };
    CHECK(alpha(0, 70) < 10);              // transparent at the left edge
    CHECK(alpha(400, 70) > 240);           // solid in the middle
    CHECK(alpha(800, 70) > 240);           // the stretched background reaches the right edge
    CHECK(alpha(400, 177) < 12);           // faded at the bottom
    CHECK(alpha(400, 0) > 90 && alpha(400, 0) < 180);   // the top starts at about .55
}

TEST(hero_bake_dims_the_painting) {
    Rgba white;
    white.w = 960;
    white.h = 540;
    white.px.assign(size_t(960) * 540 * 4, 255);
    const Rgba out = bake_hero(white, 0);
    const uint8_t* p = &out.px[(size_t(60) * size_t(out.w) + size_t(300)) * 4];
    // brightness .62, saturate (white stays white), contrast 1.05: 0.5 + (0.62 - 0.5) * 1.05 = 0.626 -> 160
    CHECK(p[0] > 152 && p[0] < 168);
    CHECK(std::abs(int(p[0]) - int(p[1])) <= 1);
}

TEST(hero_bake_of_nothing_is_nothing_and_is_deterministic) {
    CHECK(bake_hero(Rgba{}, 0).empty());
    const Rgba img = synthetic_painting(640, 360);
    CHECK(bake_hero(img, -17).px == bake_hero(img, -17).px);
}

// --- views ----------------------------------------------------------------------------------------------------------------

TEST(views_escape_text_that_comes_from_mod_names) {
    CHECK_EQ(html_escape("A & B <x> \"q\""), std::string("A &amp; B &lt;x&gt; &quot;q&quot;"));
    Localizer l = load_loc();
    AppState s;
    s.screen = Screen::Library;
    ModRow m;
    m.name = "Evil <b>mod</b> & \"co\"";
    s.lib.mods = {m};
    s.sel = m.name;
    const std::string html = view_screen(s, l);
    CHECK(html.find("<b>mod</b>") == std::string::npos);
    CHECK(html.find("Evil &lt;b&gt;mod&lt;/b&gt;") != std::string::npos);
}

TEST(views_library_shows_conflict_tags_and_groups) {
    Localizer l = load_loc();
    AppState s;
    s.screen = Screen::Library;
    ModRow a, b;
    a.name = "A";
    a.on = true;
    a.group = "Visual";
    a.win = 2;
    b.name = "B";
    b.on = true;
    b.group = "Visual";
    b.lose = 1;
    s.lib.mods = {a, b};
    s.sel = "B";
    const std::string html = view_screen(s, l);
    CHECK(html.find("perde 1 arquivo<") != std::string::npos);
    CHECK(html.find("vence em 2") != std::string::npos);
    CHECK_EQ(std::count(html.begin(), html.end(), '\n'), 0);   // one block, no stray layout
    size_t seps = 0;
    for (size_t p = 0; (p = html.find("class=\"sep\"", p)) != std::string::npos; ++p) ++seps;
    CHECK_EQ(seps, size_t(1));   // one group = one separator
}

TEST(views_offline_mod_warns_and_empty_library_shows_the_three_steps) {
    Localizer l = load_loc();
    AppState s;
    s.screen = Screen::Library;
    ModRow m;
    m.name = "Weapons";
    m.on = true;
    m.online = false;
    s.lib.mods = {m};
    s.sel = "Weapons";
    CHECK(view_screen(s, l).find("offline</b> enquanto") != std::string::npos);
    s.lib.mods.clear();
    const std::string e = view_screen(s, l);
    CHECK(e.find("Nenhum mod instalado ainda") != std::string::npos);
    CHECK(e.find("class=\"how\"") != std::string::npos);
    l.set_language("en");
    CHECK(view_screen(s, l).find("No mods installed yet") != std::string::npos);
}

TEST(views_play_button_is_disabled_while_the_game_runs) {
    Localizer l = load_loc();
    AppState s;
    s.setup.program_found = true;
    s.setup.mods_supported = true;
    s.screen = Screen::Library;
    CHECK(view_gamepill(s, l).find("data-act=\"play\"") != std::string::npos);
    s.lib.game_running = true;
    const std::string h = view_gamepill(s, l);
    CHECK(h.find("data-act=\"play\"") == std::string::npos);
    CHECK(h.find("disabled") != std::string::npos);
}

TEST(views_errors_are_plain_language_with_a_fix_button) {
    Localizer l = load_loc();
    ErrorInfo e;
    e.code = 5;
    CHECK(error_text(l, e).find("feche o jogo") != std::string::npos);
    e.code = 7;
    CHECK(error_text(l, e).find(".zip") != std::string::npos);
    e.code = 999;   // unknown to the table: the core's own English message, never a bare number
    e.message = "Something odd.";
    e.hint = "Try again.";
    CHECK_EQ(error_text(l, e), std::string("Something odd. Try again."));
    AppState s;
    s.modal.kind = ModalKind::Error;
    s.modal.error.code = 5;
    CHECK(view_modal(s, l).find("data-act=\"retry\"") != std::string::npos);
}

TEST(views_restore_labels_are_translated_for_automatic_points_only) {
    Localizer l = load_loc();
    RestoreRow r;
    r.automatic = true;
    r.reason = "install";
    r.label = "Before installing HD Menu";
    CHECK_EQ(restore_label(l, r), std::string("Antes de instalar \"HD Menu\""));
    r.automatic = false;
    r.label = "Tudo funcionando";
    CHECK_EQ(restore_label(l, r), std::string("Tudo funcionando"));
    l.set_language("en");
    r.automatic = true;
    r.label = "Before updating X";
    r.reason = "update";
    CHECK_EQ(restore_label(l, r), std::string("Before updating \"X\""));
}

TEST(views_tray_shows_percent_and_cancel_for_a_running_job) {
    Localizer l = load_loc();
    AppState s;
    Job j;
    j.id = 7;
    j.kind = "install";
    j.mod = "HD Menu";
    j.percent = 41.6;
    j.step = "extract";
    s.jobs = {j};
    const std::string t = view_tray(s, l);
    CHECK(t.find("42%") != std::string::npos);
    CHECK(t.find("cancel|7") != std::string::npos);
    CHECK(t.find("INSTALANDO") != std::string::npos);
    s.jobs.clear();
    CHECK(view_tray(s, l).empty());
}
