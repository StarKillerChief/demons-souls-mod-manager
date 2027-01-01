// SPDX-License-Identifier: MIT
// The window's pure-CPU parts: string tables, the navigation graph, header baking and the RML views.
// Synthetic data only: no art, no game files.
#include "ui/window_fit.hpp"
#include "ui/osk.hpp"
#include "ui/video_player.hpp"
#include "ui/platform_ui.hpp"
#include <thread>
#include <functional>
#include <chrono>
#include <atomic>
#include <filesystem>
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
#include "ui/app.hpp"
#include "ui/views.hpp"
#include "desmm/catalog.hpp"
#include "desmm/error.hpp"
#include "desmm/merge.hpp"
#include "ui/views_catalog.hpp"
#include "ui/catalog_rows.hpp"
#include "ui/backend_fixture.hpp"
#include "ui/views_updates.hpp"
#include "desmm/collection.hpp"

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
    for (const char* f : {"views.cpp", "app.cpp", "views_catalog.cpp", "app_catalog.cpp", "app_nexus.cpp", "views_updates.cpp", "app_updates.cpp"}) {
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
        const bool non_key = k == "nxmhandler.exe" || k == "nexusmods.app" || k == "main.rml" || k == "settings.txt" || k == "colecao.json";
        const bool ok = l.has(k) || plural || step || non_key;
        if (!ok) std::printf("    missing string key: %s\n", k.c_str());
        // Only dotted keys under the known prefixes are string keys; others are unrelated literals (like "kv.version" is).
        static const std::set<std::string> prefixes = {"tab", "step", "err", "rp", "diff", "toast", "tag", "kv", "var", "upd", "files", "notes", "vm", "rpn", "rpa", "ng", "rep", "about",
                                                       "found", "first", "open", "setup", "empty", "explore", "drop", "tray", "attn", "rm", "pill", "when", "group", "list", "offline", "src",
                                                       "brand", "app", "img", "up", "coop", "libsrv", "hint", "problem", "profile", "foot", "ex", "gen", "cat", "coll", "req", "unv", "csrc", "art", "nx", "nxa", "nxh", "nxl", "nxs", "time"};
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

TEST(ui_nav_list_keeps_down_until_its_last_row) {
    NavGraph g;
    g.begin_rebuild();
    g.add_group("list", {true, false, true});
    g.add_group("main");
    g.add_node("r1", "list", {0, 0, 400, 100});
    g.add_node("r2", "list", {0, 100, 400, 100});
    g.add_node("r3", "list", {0, 200, 400, 100});   // scrolled under the fixed foot
    g.add_node("share", "main", {250, 180, 120, 30});
    g.end_rebuild();
    CHECK(g.focus("r2"));
    CHECK(g.move(Dir::Down));
    CHECK_EQ(g.focused(), std::string("r3"));
    CHECK(g.focus("share"));
    CHECK(g.move(Dir::Up));
    CHECK(g.focused() != std::string("share"));
}

TEST(ui_nav_scrolled_cards_go_up_to_the_hidden_card_not_to_the_filters) {
    NavGraph g;
    g.begin_rebuild();
    g.add_group("cards", {true, false, false, true});
    g.add_group("filters");
    g.add_node("sort", "filters", {0, 240, 300, 30});
    g.add_node("c1", "cards", {0, -300, 280, 380});   // scrolled out of sight, behind the filters
    g.add_node("c2", "cards", {0, 350, 280, 380});
    g.end_rebuild();
    CHECK(g.focus("c2"));
    CHECK(g.move(Dir::Up));
    CHECK_EQ(g.focused(), std::string("c1"));
}

TEST(ui_right_stick_scrolls_slowly_or_fast) {
    CHECK_EQ(stick_scroll_speed(0.1f), 0.f);
    CHECK(stick_scroll_speed(0.4f) > 0.f && stick_scroll_speed(0.4f) < 0.2f);
    CHECK(stick_scroll_speed(1.f) > 0.99f);
    CHECK(stick_scroll_speed(-1.f) < -0.99f);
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
    CHECK_EQ(html_escape("x {{ y }}"), std::string("x &#123;&#123; y &#125;&#125;"));   // "{{" opens an expression in RmlUi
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
    a.win = 40;   // files; the tag counts mods
    a.win_mods = 2;
    b.name = "B";
    b.on = true;
    b.group = "Visual";
    b.lose = 1;
    s.lib.mods = {a, b};
    s.sel = "B";
    const std::string html = view_screen(s, l);
    CHECK(html.find("1 arquivo coberto por outro mod<") != std::string::npos);
    CHECK(html.find("passa à frente de 2 mods") != std::string::npos);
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
    CHECK(view_screen(s, l).find("<b>1 de 1</b>") != std::string::npos);
    CHECK(view_screen(s, l).find("Online s\xC3\xB3 no Seamless co-op, com os mesmos mods para todos") != std::string::npos);
    CHECK(view_screen(s, l).find("N\xC3\xA3o, muda a jogabilidade") != std::string::npos);
    s.lib.mods.front().on = false;   // nothing that changes gameplay is on: the look-only wording again
    CHECK(view_screen(s, l).find("No servidor padr\xC3\xA3o, o jogo fica offline.") == std::string::npos);
    s.lib.mods.clear();
    CHECK(view_screen(s, l).find("Lendo seus mods") != std::string::npos);   // not read yet: never the first page
    CHECK(view_screen(s, l).find("Nenhum mod instalado ainda") == std::string::npos);
    s.lib_loaded = true;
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
    CHECK(view_play(s, l).find("data-act=\"play\"") != std::string::npos);
    s.lib.game_running = true;
    const std::string h = view_play(s, l);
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

// --- the catalog screens ------------------------------------------------------------------------------------------------------

namespace {

CatalogView fixture_catalog(bool* ok = nullptr) {
    FixtureBackend fb;
    fb.set_catalog_index((source_dir() / "tests" / "fixtures" / "catalog" / "index.json").string());
    CatalogView v;
    desmm::ui::ErrorInfo err;
    const bool loaded = fb.catalog_load(false, v, err);
    if (ok) *ok = loaded;
    return v;
}

AppState explore_state() {
    AppState s;
    s.screen = Screen::Explore;
    bool ok = false;
    s.ex.view = fixture_catalog(&ok);
    CHECK(ok);
    s.ex.loaded = true;
    return s;
}

std::vector<std::string> ids_of(const AppState& s) {
    std::vector<std::string> out;
    for (const CatalogRow* r : visible_catalog_rows(s)) out.push_back(r->id);
    return out;
}

}  // namespace

TEST(catalog_texts_in_two_languages_and_counts) {
    CHECK_EQ(pick_text("Olá\tHello", "pt-BR"), std::string("Olá"));
    CHECK_EQ(pick_text("Olá\tHello", "en"), std::string("Hello"));
    CHECK_EQ(pick_text("same", "pt-BR"), std::string("same"));
    CHECK_EQ(format_count(5400, "pt-BR"), std::string("5.400"));
    CHECK_EQ(format_count(5400, "en"), std::string("5,400"));
    CHECK_EQ(format_count(12, "en"), std::string("12"));
    CHECK_EQ(format_count(1234567, "pt-BR"), std::string("1.234.567"));
}

TEST(explore_filters_search_sort_and_the_highlighted_entry) {
    AppState s = explore_state();
    CHECK(!s.ex.view.rows.empty());
    // the default: most downloaded, the entry with a badge first, the hidden part not listed
    auto ids = ids_of(s);
    CHECK_EQ(ids.front(), std::string("ptbr"));
    CHECK(std::find(ids.begin(), ids.end(), "fontlib") == ids.end());
    CHECK_EQ(ids[1], std::string("hdui"));    // 5400 downloads
    // accent-blind search over name, author and description, every word must match
    s.ex.q = "traducao";
    CHECK(ids_of(s) == std::vector<std::string>{"ptbr"});
    s.ex.q = "NEVOA suave";
    CHECK_EQ(ids_of(s).size(), size_t(0));      // "suave" is a variation label, not in the card's text
    s.ex.q = "nevoa";
    CHECK(ids_of(s) == std::vector<std::string>{"fog"});
    s.ex.q = "";
    s.ex.category = "visual";
    for (const auto& id : ids_of(s)) CHECK(id == "hdui" || id == "fog" || id == "hdfont");
    s.ex.category = "";
    s.ex.source = "nexus";
    CHECK(ids_of(s) == std::vector<std::string>({"hdui", "flare"}));
    s.ex.source = "github";
    for (const auto& id : ids_of(s)) CHECK(id != "hdui" && id != "flare");
    const auto gh = ids_of(s);   // one container: iterators of two temporaries are not a range
    CHECK(std::find(gh.begin(), gh.end(), "ptbr") != gh.end());   // generated counts as GitHub
    s.ex.source = "";
    s.ex.sort = "name";
    CHECK(visible_catalog_rows(s).front()->id != std::string());
    s.ex.sort = "recent";
    CHECK_EQ(ids_of(s).front(), std::string("ptbr"));    // created 2026-11-11 is the newest
    s.ex.sort = "updated";
    CHECK_EQ(ids_of(s).front(), std::string("flare"));   // updated 2026-11-18 is the newest
}

TEST(explore_cards_show_the_state_of_each_mod) {
    Localizer l = load_loc();
    AppState s = explore_state();
    ModRow flare;
    flare.name = "Correção de reflexo de lente (exemplo)";
    flare.catalog = "flare";
    flare.on = true;
    flare.update = "2.0";
    s.lib.mods = {flare};
    s.ex.sel = "fog";
    Job j;
    j.id = 4;
    j.kind = "catalog";
    j.key = "hdfont";
    j.mod = "Fonte em alta resolução (exemplo)";
    j.percent = 37;
    j.step = "download";
    s.jobs = {j};
    const std::string h = view_screen(s, l);
    CHECK(h.find("data-act=\"cinst|hdui\"") != std::string::npos);   // a Nexus entry installs through the Nexus client (the key is asked for there)
    CHECK(h.find("data-act=\"cinst|rebal\"") != std::string::npos);  // a GitHub one can
    CHECK(h.find("Instalado") != std::string::npos);                 // flare, by its catalog id
    CHECK(h.find("data-act=\"upd|Correção de reflexo de lente (exemplo)\"") != std::string::npos);   // its update button
    CHECK(h.find("3 variações") != std::string::npos);               // fog
    CHECK(h.find("width:37%") != std::string::npos);                 // the running download, on its card
    CHECK(h.find("Opcional") != std::string::npos);                  // the translation's badge
    CHECK(h.find("2.200↓") != std::string::npos || h.find("2.200") != std::string::npos);
    // the side panel of an entry with variations and an extra: the picker, the author's pick, the install button naming it
    CHECK(h.find("ESCOLHA A VARIAÇÃO") != std::string::npos);
    CHECK(h.find("recomendada pelo autor") != std::string::npos);
    CHECK(h.find("EXTRAS OPCIONAIS") != std::string::npos);
    CHECK(h.find("cvar|fog|strong") != std::string::npos);
    CHECK(h.find("cx|fog|sky") != std::string::npos);
    CHECK(h.find("Instalar &quot;Suave&quot;") != std::string::npos);
    s.ex.pick["fog"] = "strong";
    s.ex.extras["fog"] = {"sky"};
    const std::string h2 = view_screen(s, l);
    CHECK(h2.find("Instalar &quot;Forte&quot; + extra") != std::string::npos);
    // a catalog entry that points at Nexus: it installs through the Nexus client, and keeps a way to its page
    s.ex.sel = "hdui";
    const std::string n = view_screen(s, l);
    CHECK(n.find("curl|hdui") != std::string::npos);
    CHECK(n.find("cinstgo|hdui") != std::string::npos);
    // an announced one
    s.ex.sel = "qol";
    CHECK(view_screen(s, l).find("cinstgo|qol") == std::string::npos);
    // the generated entry: the font choice
    s.ex.sel = "ptbr";
    const std::string g = view_screen(s, l);
    CHECK(g.find("copt|ptbr|fonts|original") != std::string::npos);
    CHECK(g.find("copt|ptbr|fonts|novas") != std::string::npos);
    CHECK(g.find("no seu PC") != std::string::npos);
    // emoji of a GitHub page have no letters in our fonts: left out instead of an empty box
    for (auto& r : s.ex.view.rows)
        if (r.id == "ptbr") r.details = "PC · \xE2\x9C\x85 Suportado \xF0\x9F\x8E\xAE não";
    CHECK(view_screen(s, l).find("PC · Suportado não") != std::string::npos);
    // the same order for all of them: Install first, then the choices, the notices, the page (a website: a globe, never a folder) and the facts
    for (const char* id : {"fog", "hdui", "ptbr"}) {
        s.ex.sel = id;
        const std::string whole = view_screen(s, l), p = whole.substr(whole.find("class=\"pdesc"));
        const size_t go = p.find(std::string("cinstgo|") + id), facts = p.find("class=\"kvg\"");
        CHECK(go != std::string::npos && facts != std::string::npos);
        CHECK(go < facts);
        for (const char* later : {"class=\"sect\"", "class=\"notice", "class=\"kv\"", "curl|"}) CHECK(p.find(later) == std::string::npos || go < p.find(later));
        CHECK(p.find("ic-folder") == std::string::npos);
        CHECK(whole.find("nexusmods.com") == std::string::npos);
    }
}

TEST(explore_while_loading_failing_and_with_nothing_found) {
    Localizer l = load_loc();
    AppState s;
    s.screen = Screen::Explore;
    s.ex.loading = true;
    CHECK(view_screen(s, l).find("Carregando o catálogo") != std::string::npos);
    s.ex.loading = false;
    const std::string failed = view_screen(s, l);
    CHECK(failed.find("O catálogo não abriu") != std::string::npos);
    CHECK(failed.find("cretry") != std::string::npos);
    s = explore_state();
    s.ex.q = "zzzz";
    CHECK(view_screen(s, l).find("Nenhum mod encontrado") != std::string::npos);
    // a saved copy is said to be a saved copy
    s.ex.q.clear();
    s.ex.view.sources.push_back({"https://c.invalid/i.json", true, true, 3, ""});
    CHECK(view_screen(s, l).find("última cópia salva") != std::string::npos);
    s.ex.view.sources.push_back({"https://d.invalid/i.json", false, false, 0, "x"});
    CHECK(view_screen(s, l).find("https://d.invalid/i.json") != std::string::npos);
    // the typed text is escaped
    s.ex.q = "<b>\"";
    CHECK(view_screen(s, l).find("<b>\"") == std::string::npos);
}

TEST(explore_modals_say_what_they_do) {
    Localizer l = load_loc();
    AppState s = explore_state();
    s.modal.kind = ModalKind::Requirements;
    s.modal.arg = "hdfont";
    std::string m = view_modal(s, l);
    CHECK(m.find("Este mod precisa de outros") != std::string::npos);
    CHECK(m.find("Biblioteca de fontes") != std::string::npos);
    CHECK(m.find("creqgo|hdfont") != std::string::npos);
    CHECK(m.find("creqonly|hdfont") != std::string::npos);       // or only the chosen one
    s.modal = Modal{};
    s.modal.kind = ModalKind::Unverified;
    s.modal.arg = "update";
    s.modal.install_name = "A <mod>";
    m = view_modal(s, l);
    CHECK(m.find("código de conferência") != std::string::npos);
    CHECK(m.find("unvgo") != std::string::npos);
    CHECK(m.find("A &lt;mod&gt;") != std::string::npos);
    s.modal = Modal{};
    s.modal.kind = ModalKind::CatalogOptions;
    s.modal.arg = "fog";
    m = view_modal(s, l);
    CHECK(m.find("Este mod tem 3 variações") != std::string::npos);
    CHECK(m.find("cinstgo|fog") != std::string::npos);
    // an error that carries a link to the author's page offers it
    s.modal = Modal{};
    s.modal.kind = ModalKind::Error;
    s.modal.error.code = 48;
    s.modal.error_related = {"https://www.nexusmods.com/demonssouls/mods/1"};
    CHECK(view_modal(s, l).find("modalurl") != std::string::npos);
    s.modal.error_related = {"javascript:alert(1)"};
    CHECK(view_modal(s, l).find("modalurl") == std::string::npos);
    // sources
    s.modal = Modal{};
    s.modal.kind = ModalKind::CatalogSources;
    s.ex.sources = {{"https://a.invalid/i.json", true}, {"C:\\x\\i.json", false}};
    m = view_modal(s, l);
    CHECK(m.find("srcrm|1") != std::string::npos);
    CHECK(m.find("C:\\x\\i.json") != std::string::npos);
    CHECK(m.find("Embutido no Mod Manager") != std::string::npos);
}

namespace {
std::string long_code() {
    std::string code = "DES";
    for (int i = 0; i < 80; ++i) code += "-AB" + std::to_string(1000 + i).substr(1) + "X";
    return code;
}
size_t count_of(const std::string& h, const std::string& what) {
    size_t n = 0;
    for (size_t at = h.find(what); at != std::string::npos; at = h.find(what, at + 1)) ++n;
    return n;
}
}  // namespace

TEST(collections_two_tabs_and_the_share_states) {
    Localizer l = load_loc();
    AppState s = explore_state();
    s.screen = Screen::Collections;
    ModRow a, b, merged;
    a.name = "Tradução";
    a.on = true;
    a.version = "0.1";
    b.name = "Fog";
    b.on = false;
    merged.name = desmm::kMergedModName;
    merged.on = true;
    merged.made_by_manager = true;
    s.lib.mods = {a, b, merged};
    std::string h = view_screen(s, l);
    CHECK(h.find("ctab|share") != std::string::npos && h.find("ctab|install") != std::string::npos);
    CHECK(h.find("Seus 2 mods, na ordem em que carregam") != std::string::npos);        // the combined pack is not counted
    CHECK(h.find("Mods combinados") == std::string::npos && h.find(desmm::kMergedModName) == std::string::npos);
    CHECK(h.find("data-act=\"cshare\"") != std::string::npos && h.find("Gerar código") != std::string::npos);
    CHECK(h.find("código curto") == std::string::npos && h.find("Continuum") == std::string::npos);
    CHECK(h.find("COLEÇÕES</div>") == std::string::npos);                                 // no ready-made list on the share tab
    // the code: one line with the start and an ellipsis, the real count, a red Copy
    s.coll.share_text = "{}";
    s.coll.share_code = long_code();
    s.coll.share_mods = 2;
    h = view_screen(s, l);
    const std::string n = std::to_string(s.coll.share_code.size());
    CHECK(h.find(n + " caracteres. O botão Copiar leva o código inteiro.") != std::string::npos);
    CHECK(h.find("…</div>") != std::string::npos);
    CHECK(h.find(s.coll.share_code) == std::string::npos);                               // never the whole code on screen
    CHECK(h.find("class=\"btn primary\" data-act=\"ccopy\"") != std::string::npos);      // Copy is the red primary action
    CHECK(h.find("data-act=\"csave\"") != std::string::npos);
    CHECK(count_of(h, "btn primary") == 1);
    s.coll.share_code.clear();                                                           // too big: the file only
    h = view_screen(s, l);
    CHECK(h.find("data-act=\"ccopy") == std::string::npos && h.find("csave") != std::string::npos);
    CHECK(h.find("mods demais para um código") != std::string::npos);
    // nothing on: the empty state sends to the Library
    s.lib.mods = {b};
    s.coll.share_text.clear();
    h = view_screen(s, l);
    CHECK(h.find("Nenhum mod ligado") != std::string::npos && h.find("go|lib") != std::string::npos);
    CHECK(h.find("cshare") == std::string::npos);
}

TEST(collections_install_tab_states_and_the_ready_made_list) {
    Localizer l = load_loc();
    AppState s = explore_state();
    s.screen = Screen::Collections;
    s.coll.tab = "install";
    std::string h = view_screen(s, l);
    CHECK(h.find("Cole o código do seu amigo") != std::string::npos);
    CHECK(h.find("cpaste") != std::string::npos && h.find("copenfile") != std::string::npos);
    CHECK(h.find("cinstcoll|3") != std::string::npos);                                   // the catalogue's four collections, under the paste field
    CHECK(h.find("Só a tradução") != std::string::npos);
    CHECK(h.find("OU ESCOLHA UMA COLEÇÃO PRONTA") != std::string::npos);
    AppState none = s;
    none.ex.view.collections.clear();
    h = view_screen(none, l);
    CHECK(h.find("COLEÇÃO PRONTA") == std::string::npos && h.find("Nenhuma coleção") == std::string::npos);   // none in the catalogue: nothing at all
    // an invalid code: the plain message, the start of what was pasted, a way to paste again
    s.coll.paste = long_code();
    s.coll.error = "Parece cortado no final.";
    h = view_screen(s, l);
    CHECK(h.find("Esse código não vale.") != std::string::npos && h.find("Parece cortado no final.") != std::string::npos);
    CHECK(h.find("Colar de novo") != std::string::npos);
    CHECK(h.find(std::to_string(s.coll.paste.size()) + " caracteres colados.") != std::string::npos);
    // the review: rows with what happens to each, red Install with the count, Cancel
    s.coll.error.clear();
    s.coll.review = true;
    s.coll.plan.name = "Visual";
    s.coll.plan.rows = {{"fog", "Névoa", "install", "1.0", "", "", ""},
                        {"", "Meu ajuste", "unknown", "", "", "no", "https://example.invalid/x"},
                        {"hdui", "Ícones", "unavailable", "", "", "", "https://www.nexusmods.com/demonssouls/mods/1"},
                        {"ptbr", "Tradução", "differs", "v0.1.2", "v0.1.1", "", ""},
                        {"x", "Outro", "present", "", "", "", ""}};
    s.coll.plan.to_install = 1;
    h = view_screen(s, l);
    CHECK(h.find("Coleção de um amigo: 5 mods") != std::string::npos);
    CHECK(h.find("Instalar e aplicar a coleção") != std::string::npos && h.find("cplango") != std::string::npos && h.find("collclear") != std::string::npos);
    CHECK(h.find("será baixado") != std::string::npos && h.find("já instalado") != std::string::npos);
    CHECK(h.find("curlplan|1") != std::string::npos && h.find("curlplan|2") != std::string::npos);
    CHECK(h.find("instalado v0.1.1 (a coleção usa v0.1.2)") != std::string::npos);
    CHECK(h.find("COLEÇÃO PRONTA") == std::string::npos);                                // the ready-made list is for the empty tab only
    CHECK(h.find("Nada muda até você confirmar") != std::string::npos);
    s.coll.plan.to_install = 0;
    CHECK(view_screen(s, l).find("Aplicar a coleção") != std::string::npos);
    // installing: the bar, no install button; installed: see it in the Library
    Job j;
    j.kind = "collection";
    j.percent = 42;
    s.jobs.push_back(j);
    h = view_screen(s, l);
    CHECK(h.find("Instalando… 42 %") != std::string::npos && h.find("cplango") == std::string::npos);
    s.jobs.clear();
    s.coll.done = true;
    h = view_screen(s, l);
    CHECK(h.find("Coleção instalada") != std::string::npos && h.find("go|lib") != std::string::npos);
    // English has every key
    l.set_language("en");
    CHECK(view_screen(s, l).find("coll.") == std::string::npos);
}

TEST(collections_copy_takes_the_whole_code_and_paste_reads_it_back) {
    Localizer l = load_loc();
    FixtureBackend fb(Fixture::Library);
    std::string clip;
    Platform plat;
    plat.set_clipboard = [&clip](const std::string& t) { clip = t; };
    plat.get_clipboard = [&clip] { return clip; };
    App app(fb, l, AppSettings{}, plat, true);
    app.dispatch("cshare");
    app.update(0.05);
    app.dispatch("ccopy");
    const std::string code = app.state().coll.share_code;
    CHECK(code.size() > 40);
    CHECK_EQ(clip, code);                                                                // the whole code, not the shortened line on screen
    app.dispatch("ctab|install");
    app.dispatch("cpaste");
    app.update(0.05);
    CHECK_EQ(app.state().coll.paste, code);                                              // the pasted field keeps the full text
    CHECK(app.state().coll.review);
    CHECK(app.state().coll.error.empty());
    // his own code: the title and an orange notice say so; a friend's (one mod less) does not
    CHECK(app.state().coll.plan.mine);
    std::string page = view_screen(app.state(), l);
    CHECK(page.find("A sua própria coleção") != std::string::npos && page.find("Coleção de um amigo:") == std::string::npos);
    CHECK(page.find("notice warn") != std::string::npos && page.find("este é o seu próprio código") != std::string::npos);
    auto theirs = desmm::collection_from_any(code);
    CHECK(theirs.ok());
    theirs->items.pop_back();
    clip = desmm::collection_to_code(theirs.value());
    app.dispatch("cpaste");
    app.update(0.05);
    CHECK(app.state().coll.review && !app.state().coll.plan.mine);
    page = view_screen(app.state(), l);
    CHECK(page.find("Coleção de um amigo:") != std::string::npos && page.find("seu próprio código") == std::string::npos);
    // a cut code is refused in plain words and nothing is on the review
    clip = code.substr(0, code.size() / 2);
    app.dispatch("cpaste");
    app.update(0.05);
    CHECK(!app.state().coll.review);
    CHECK(!app.state().coll.error.empty());
    // nothing copied
    clip.clear();
    app.dispatch("cpaste");
    CHECK(app.state().coll.error.find("Não há nada copiado") != std::string::npos);
}

TEST(ui_the_players_own_mods_can_be_searched_in_collections) {
    using namespace desmm::ui;
    Localizer l = load_loc();
    AppState s;
    for (const char* n : {"Primeiro mod", "Névoa leve", "Terceiro"}) {
        ModRow m;
        m.name = n, m.on = true;
        s.lib.mods.push_back(m);
    }
    CHECK(collections_html(s, l).find("id=\"cq\"") != std::string::npos);
    s.coll.q = "nevoa";   // accents do not matter
    const std::string h = share_rows_html(s, l);
    CHECK(h.find("Névoa leve") != std::string::npos && h.find("Terceiro") == std::string::npos);
    CHECK(h.find("<span class=\"n\">2") != std::string::npos);   // it keeps its place in the order
    s.coll.q = "zzz";
    CHECK(share_rows_html(s, l).find("zzz") != std::string::npos);
    s.lib.mods.clear();
    CHECK(collections_html(s, l).find("id=\"cq\"") == std::string::npos);
}

TEST(ui_a_tap_of_r3_reloads_and_a_hold_is_the_fog_on_every_tab) {
    using namespace desmm::ui;
    Localizer l = load_loc();
    FixtureBackend fb(Fixture::Library);
    AppSettings set;
    set.setup_done = true;
    App app(fb, l, set, Platform{}, true);
    app.start();
    const auto run = [&](int n) { for (int i = 0; i < n; ++i) app.update(0.05); };
    run(6);
    const auto press = [&](int frames) {
        app.on_pad_button(PadButton::RightStick, true, PadFamily::PS5);
        run(frames);
        app.on_pad_button(PadButton::RightStick, false, PadFamily::PS5);
        run(4);
    };
    const bool fog = app.state().fog_paused;
    press(1);
    CHECK(app.state().done_btn == "refreshlib" && app.state().fog_paused == fog);
    CHECK(app.state().toast.find("Lista recarregada") != std::string::npos);
    press(20);
    CHECK(app.state().fog_paused != fog);
    app.dispatch("go|explore");
    run(4);
    press(20);
    CHECK(app.state().fog_paused == fog);
}

TEST(ui_the_bookmark_adds_and_removes_a_favorite_and_saves_it) {
    using namespace desmm::ui;
    Localizer l = load_loc();
    FixtureBackend fb(Fixture::Library);
    AppSettings set;
    set.setup_done = true;
    App app(fb, l, set, Platform{}, true);
    std::vector<std::string> saved;
    app.settings_save = [&](const AppSettings& s) { saved = s.favs; };
    app.start();
    const auto settle = [&] { for (int i = 0; i < 6; ++i) app.update(0.05); };
    settle();
    app.dispatch("go|explore");
    settle();
    const auto rows = visible_catalog_rows(app.state());
    CHECK(!rows.empty());
    const std::string id = rows.front()->id;
    app.dispatch("fav|" + id);
    settle();
    CHECK(saved.size() == 1 && is_favorite(app.state().ex, id));
    CHECK(rows.size() > 1);
    app.dispatch("bsel|" + rows.back()->id);
    settle();
    CHECK(app.state().ex.sel != id);
    app.dispatch("ccat|fav");
    settle();
    CHECK_EQ(app.state().ex.sel, id);   // the panel shows a mod of the list
    CHECK_EQ(visible_catalog_rows(app.state()).size(), size_t(1));
    app.dispatch("fav|" + id);
    settle();
    CHECK(saved.empty() && visible_catalog_rows(app.state()).empty());
    CHECK(explore_grid_html(app.state(), l).find("ccat|") != std::string::npos);   // the way back to every mod
}

TEST(ui_the_window_fits_every_screen_and_the_interface_is_never_cut) {
    using namespace desmm::ui;
    const int screens[][2] = {{1024, 720}, {1280, 680}, {1366, 728}, {1280, 760}, {1600, 860}, {1827, 1080}, {1920, 1040}, {2560, 1400}, {3440, 1400}, {3840, 2120}, {1080, 1880}};
    for (const auto& s : screens)
        for (const float scale : {1.f, 1.25f, 1.5f, 1.75f, 2.f, 2.5f, 3.f}) {
            const WindowFit f = fit_window(scale, s[0], s[1]);
            CHECK(f.w < s[0] && f.h < s[1] && f.min_w <= f.w && f.min_h <= f.h && f.min_w > 0 && f.min_h > 0);
            const int sizes[][2] = {{s[0], s[1]}, {f.w, f.h}, {f.min_w, f.min_h}};
            for (const auto& z : sizes) {
                const float u = fit_ui_scale(scale, z[0], z[1]);
                CHECK(u <= scale && u >= 0.5f);
                CHECK(float(z[0]) / u >= float(kMinW) - 1.f && float(z[1]) / u >= float(kMinH) - 1.f);   // room for the whole interface
            }
        }
    CHECK_EQ(fit_ui_scale(1.5f, 1827, 1080), 1.5f);   // a 1080p screen at 150%, maximized: as before
    const WindowFit f = fit_window(1.5f, 1827, 1080);   // ... and restored: it was 1770 x 1170 there, cut at the top and the bottom
    CHECK(f.w == 1607 && f.h == 950);
    CHECK_EQ(fit_ui_scale(1.5f, f.w, f.h), 1.25f);
}

TEST(ui_a_filter_pressed_again_goes_off) {
    using namespace desmm::ui;
    Localizer l = load_loc();
    FixtureBackend fb(Fixture::Library);
    AppSettings set;
    set.setup_done = true;
    App app(fb, l, set, Platform{}, true);
    const auto act = [&](const std::string& a) { app.dispatch(a); for (int i = 0; i < 6; ++i) app.update(0.05); };
    app.start();
    act("go|explore");
    const auto lit = [&](const std::string& a) {
        const std::string h = explore_html(app.state(), l);
        const size_t at = h.find("data-act=\"" + a + "\"");
        return at != std::string::npos && h.substr(h.rfind("<span", at), at - h.rfind("<span", at)).find(" cur") != std::string::npos;
    };
    for (const char* k : {"popular", "recent", "updated"}) {
        const std::string a = std::string("csort|") + k;
        if (!lit(a)) act(a);
        CHECK(lit(a));
        act(a);
        CHECK(!lit(a) && app.state().ex.sort.empty());
    }
    CHECK(!lit("csort|popular"));
    for (const std::string a : {"ccat|visual", "ccat|fav"}) {
        act(a);
        CHECK(lit(a) && !lit("ccat|"));
        act(a);
        CHECK(!lit(a) && lit("ccat|"));
    }
    act("ccat|");
    CHECK(lit("ccat|"));   // "All" stays
    for (const char* a : {"fps3", "fprog"}) {
        const bool was = lit(a);
        act(a);
        CHECK(lit(a) != was);
        act(a);
        CHECK(lit(a) == was);
    }
}

TEST(ui_an_installed_mod_with_an_update_offers_the_update_in_its_place) {
    using namespace desmm::ui;
    Localizer l = load_loc();
    AppState s;
    s.screen = Screen::Explore;
    s.lang = "pt-BR";
    s.ex.loaded = true;
    CatalogRow r;
    r.id = "x", r.name = "X", r.kind = "github", r.installable = true, r.folder_name = "X";
    s.ex.view.rows = {r};
    s.ex.sel = "x";
    ModRow m;
    m.name = "X", m.catalog = "x", m.on = true;
    s.lib.mods = {m};
    std::string h = explore_side_html(s, l);
    const size_t row = h.find("class=\"instrow\"");
    CHECK(row != std::string::npos && h.find("rm|X") > row && h.find("fav|x") > h.find("rm|X") && h.find("fav|x") < h.find("viewlib|X"));
    s.lib.mods[0].update = "2.0";
    h = explore_side_html(s, l);
    CHECK(h.find("upd|X") != std::string::npos && h.find("rm|X") == std::string::npos && h.find("fav|x") != std::string::npos);
}

TEST(ui_a_message_about_something_not_done_is_red) {
    using namespace desmm::ui;
    Localizer l = load_loc();
    AppState s;
    s.toast = "x";
    CHECK(view_toast(s, l).find("toastc bad") == std::string::npos);
    s.toast_bad = true;
    CHECK(view_toast(s, l).find("toastc bad") != std::string::npos);
}

TEST(ui_a_mod_deleted_in_explorer_leaves_the_list_and_is_told_once) {
    using namespace desmm::ui;
    Localizer l = load_loc();
    FixtureBackend fb(Fixture::Library);
    AppSettings set;
    set.setup_done = true;
    App app(fb, l, set, Platform{}, true);
    const auto settle = [&] { for (int i = 0; i < 6; ++i) app.update(0.05); };
    const auto listed = [&](const std::string& n) { return std::any_of(app.state().lib.mods.begin(), app.state().lib.mods.end(), [&](const ModRow& m) { return m.name == n; }); };
    app.start();
    settle();
    const std::string a = app.state().lib.mods[0].name, b = app.state().lib.mods[1].name;
    fb.delete_folder(a);   // in Explorer; coming back to the window is enough
    app.set_window_active(false);
    app.set_window_active(true);
    settle();
    CHECK(!listed(a));
    CHECK(app.state().modal.kind == ModalKind::Gone);
    CHECK(view_modal(app.state(), l).find("data-act=\"goneback\"") != std::string::npos);
    app.dispatch("goneback");
    settle();
    CHECK(listed(a) && fb.forgets == 0 && app.state().modal.kind == ModalKind::None);
    fb.delete_folder(b, "");   // nothing kept: no button to put it back; another tab and back is enough too
    app.dispatch("go|explore");
    app.dispatch("go|lib");
    settle();
    CHECK(!listed(b) && app.state().modal.kind == ModalKind::Gone);
    CHECK(view_modal(app.state(), l).find("goneback") == std::string::npos);
    app.dispatch("close");
    settle();
    CHECK_EQ(fb.forgets, 1);
    app.dispatch("refreshlib");
    settle();
    CHECK(app.state().modal.kind == ModalKind::None && app.state().done_btn == "refreshlib");
}

TEST(ui_a_video_its_owner_keeps_on_youtube_says_so_and_opens_there) {
    using namespace desmm::ui;
    CHECK(video_refused_by_owner("youtube: error 150") && video_refused_by_owner("youtube: error 101"));
    CHECK(!video_refused_by_owner("youtube: error 5") && !video_refused_by_owner("no WebView2"));
    struct Refuser : IVideoPlayer {
        void set_bounds(int, int, int, int) override {}
        void toggle_pause() override {}
    };
    for (const bool owner : {true, false}) {
        Localizer l = load_loc();
        FixtureBackend fb(Fixture::Library);
        AppSettings set;
        set.setup_done = true;
        VideoEvents ev;
        int played = 0;
        Platform plat;
        plat.video_player = [&](const std::string&, VideoEvents e) -> std::unique_ptr<IVideoPlayer> {
            ev = std::move(e);
            ++played;
            return std::make_unique<Refuser>();
        };
        App app(fb, l, set, plat, true);
        const auto settle = [&] { for (int i = 0; i < 6; ++i) app.update(0.05); };
        app.start();
        settle();
        app.dispatch("go|explore");
        settle();
        app.dispatch("bsel|nexus-4821");
        settle();
        MediaRow video, photo;
        video.video = true;
        video.video_id = "exemplo0001";
        MediaSet ms;
        ms.loaded = true;
        ms.items = {video, photo};
        app.mutable_state().media["nexus-4821"] = ms;
        app.dispatch("gopen|nexus-4821");
        settle();
        app.dispatch("vplay");
        CHECK_EQ(played, 1);
        if (!played) return;
        ev.failed(owner ? "youtube: error 150" : "youtube: error 5");
        settle();
        const std::string h = view_viewer(app.state(), l);
        CHECK((h.find("O dono deste vídeo") != std::string::npos) == owner);
        CHECK(h.find("data-act=\"vopen\"") != std::string::npos && h.find("vplay") == std::string::npos);
        app.dispatch("vopen");
        CHECK(fb.last_url.rfind("https://www.youtube.com/watch?v=", 0) == 0);
        app.dispatch("gstep|nexus-4821|1");   // the next picture has nothing to do with it
        CHECK(!app.state().viewer.failed && !app.state().viewer.refused);
    }
}

TEST(ui_a_mod_with_nothing_for_the_ps3_game_is_said_after_the_install) {
    Localizer l = load_loc();
    FixtureBackend fb(Fixture::Library);
    AppSettings set;
    set.setup_done = true;
    App app(fb, l, set, Platform{}, true);
    const auto settle = [&] { for (int i = 0; i < 6; ++i) app.update(0.05); };
    app.start();
    settle();
    CHECK(app.state().modal.kind == ModalKind::None);   // the ones that were there already are not asked about
    app.dispatch("testnxm|nxm://demonssouls/mods/1398/files/13981?key=a&expires=9999999999");
    settle();
    app.dispatch("nxmok");
    settle();
    CHECK(app.state().modal.kind == ModalKind::WrongGame);
    const std::string h = view_modal(app.state(), l);
    CHECK(h.find("não serve no jogo de PS3") != std::string::npos && h.find("rmok|HUD do remake (exemplo)") != std::string::npos);
    app.dispatch("close");
    app.dispatch("tog|HUD do remake (exemplo)");
    settle();
    CHECK(app.state().modal.kind == ModalKind::None);   // said once
}

TEST(the_footer_shows_the_header_art_progress_and_the_library_the_update_tags) {
    Localizer l = load_loc();
    AppState s;
    s.screen = Screen::Library;
    s.art_busy = true;
    s.art_pct = 44;
    const std::string f = view_foot(s, l);
    CHECK(f.find("Preparando as imagens do cabeçalho") != std::string::npos);
    CHECK(f.find("width:44%") != std::string::npos);
    s.art_busy = false;
    CHECK(view_foot(s, l).find("Preparando as imagens") == std::string::npos);
    ModRow m;
    m.name = "A";
    m.on = true;
    m.update = "2.0";
    s.lib.mods = {m};
    s.sel = "A";
    UpdateRow u;
    u.name = "A";
    u.available = true;
    u.latest = "2.0";
    u.digest_missing = true;
    s.updates["A"] = u;
    const std::string lib = view_screen(s, l);
    CHECK(lib.find("Nova versão 2.0") != std::string::npos);
    CHECK(lib.find("Ver atualizações (1)") != std::string::npos);
    CHECK(lib.find("upd|A") != std::string::npos);
    CHECK(lib.find("não publicou o código de conferência") != std::string::npos);     // the plain warning before the click
    // a generated mod: the font choice in the library
    ModRow g;
    g.name = "Tradução PT-BR";
    g.on = true;
    g.generated = true;
    g.options = "fonts=novas";
    s.lib.mods = {g};
    s.sel = g.name;
    const std::string gl = view_screen(s, l);
    CHECK(gl.find("genopt|Tradução PT-BR|fonts|original") != std::string::npos);
    CHECK(gl.find("genopt|Tradução PT-BR|fonts|novas") != std::string::npos);
}

TEST(the_fixture_catalog_parses_through_the_real_parser_and_in_english) {
    bool ok = false;
    const CatalogView v = fixture_catalog(&ok);
    CHECK(ok);
    CHECK_EQ(v.rows.size(), size_t(8));
    CHECK_EQ(v.collections.size(), size_t(4));
    CHECK(!v.collections[0].text.empty());                      // a collection carries its share file
    Localizer l = load_loc("en");
    AppState s = explore_state();
    s.lang = "en";
    s.ex.sel = "fog";
    const std::string h = view_screen(s, l);
    CHECK(h.find("Popular") != std::string::npos);
    CHECK(h.find("Example mod with three variations") != std::string::npos);
    CHECK(h.find("3 variations") != std::string::npos);
    s.screen = Screen::Collections;
    CHECK(view_screen(s, l).find("Share my mods") != std::string::npos);
}

TEST(views_the_licences_modal_shows_the_text_and_the_memory_error_is_plain) {
    Localizer l = load_loc();
    AppState s;
    s.modal.kind = ModalKind::About;
    CHECK(view_modal(s, l).find("data-act=\"licenses\"") != std::string::npos);   // the About box has the button
    s.modal.kind = ModalKind::Licenses;
    s.modal.arg = "libarchive <BSD> notice";
    const std::string h = view_modal(s, l);
    CHECK(h.find("class=\"lic\"") != std::string::npos);
    CHECK(h.find("libarchive &lt;BSD&gt; notice") != std::string::npos);   // escaped
    ErrorInfo e;
    e.code = 34;
    e.subject = "640";
    const std::string t = error_text(l, e);
    CHECK(t.find("640 MB") != std::string::npos);
}

TEST(drop_review_and_update_centre_are_drawn_with_a_status_for_each_item) {
    Localizer l = load_loc();
    AppState s;
    s.screen = Screen::Library;
    s.modal.kind = ModalKind::DropReview;
    DropItem a;
    a.name = "Novo";
    a.status = "new";
    DropItem b;
    b.name = "Velho";
    b.status = "update";
    b.detail = "1.0";
    b.version = "1.1";
    DropItem c;
    c.name = "Futuro";
    c.status = "newer";
    c.detail = "3.0";
    c.checked = false;
    DropItem d;
    d.name = "Quebrado.zip";
    d.status = "invalid";
    d.detail = "sem arquivos";
    d.checked = false;
    s.modal.drops = {a, b, c, d};
    const std::string h = view_modal(s, l);
    CHECK(h.find("Instalar estes mods?") != std::string::npos);
    CHECK(h.find("Atualiza da 1.0") != std::string::npos);
    CHECK(h.find("Já tem versão mais nova") != std::string::npos);
    CHECK(h.find("Instalar 2") != std::string::npos);
    CHECK(h.find("dtog|1") != std::string::npos);
    CHECK(h.find("dtog|3") == std::string::npos);   // an invalid package cannot be ticked
    s.modal = Modal{};
    s.modal.kind = ModalKind::UpdateCentre;
    s.updates_checked = true;
    CHECK(view_modal(s, l).find("Tudo em dia") != std::string::npos);
}

// --- wave 4: prompts, fog switch, co-op wording -------------------------------------------------------------------------

TEST(ui_the_pc_dialog_footer_names_the_other_folder_shortcut_for_pad_and_keyboard) {
    Localizer l = load_loc();
    AppState s;
    s.screen = Screen::Library;
    s.modal.kind = ModalKind::PcPick;
    s.prompt = "ps";
    const std::string pad = view_foot(s, l);
    CHECK(pad.find("Outra pasta") != std::string::npos);
    CHECK(pad.find("g-sq") != std::string::npos && pad.find("g-tri") == std::string::npos);        // the Square glyph, not a text box
    s.prompt = "kb";
    const std::string kb = view_foot(s, l);
    CHECK(kb.find("Outra pasta") != std::string::npos);
    CHECK(kb.find("Ctrl+O") != std::string::npos);
}

TEST(ui_the_footer_carries_the_fog_switch_and_the_windows_setting_locks_it) {
    Localizer l = load_loc();
    AppState s;
    s.screen = Screen::Library;
    CHECK(view_foot(s, l).find("Névoa: ligada") != std::string::npos);
    CHECK(view_foot(s, l).find("data-act=\"fogtog\"") != std::string::npos);
    s.fog_paused = true;
    CHECK(view_foot(s, l).find("Névoa: pausada") != std::string::npos);
    for (const char* pad : {"ps", "xbox"}) {   // with a controller: the same bar on every screen, no "Options + ..." list
        for (Screen sc : {Screen::Library, Screen::Explore, Screen::Collections, Screen::Restore}) {
            s.prompt = pad;
            s.screen = sc;
            const std::string b = view_foot(s, l);
            CHECK(b.find(std::string(pad) == "ps" ? ">R3<" : ">RS<") != std::string::npos && b.find("Segure") != std::string::npos);   // held: the fog; a tap reads the list again
            CHECK(b.find("data-act=\"fogtog\"") != std::string::npos && b.find("data-act=\"help\"") != std::string::npos);
            CHECK(b.find("data-act=\"openmods\"") == std::string::npos && b.find("data-act=\"about\"") == std::string::npos);
        }
    }
    s.prompt = "kbm";
    s.reduce_motion = true;
    const std::string f = view_foot(s, l);
    CHECK(f.find("parada pelo Windows") != std::string::npos);
    CHECK(f.find("data-act=\"fogtog\"") == std::string::npos);
}

TEST(ui_select_and_start_are_drawn_as_plates_and_the_coop_wording_is_true_to_the_rules) {
    Localizer l = load_loc();
    AppState s;
    s.screen = Screen::Library;
    s.prompt = "ps";
    s.lib.mods.clear();
    CHECK(view_foot(s, l).find(">Y<") == std::string::npos);
    const std::string body = l.tr("coop.body");
    CHECK(body.find("todos com <b>os mesmos mods</b>") != std::string::npos);   // never "works with any mod" without the condition
    CHECK(body.find("Seamless co-op") != std::string::npos);
    CHECK(l.tr("offline.maps.note").find("objetos novos") != std::string::npos);
}

TEST(restore_rows_are_in_portuguese_and_the_merges_steps_read_as_one_row) {
    Localizer l = load_loc();
    AppState s;
    s.screen = Screen::Restore;
    const int64_t now = int64_t(std::time(nullptr));
    auto mk = [&](const char* id, const char* label, const char* reason, int64_t t) {
        RestoreRow r;
        r.id = id;
        r.label = label;
        r.reason = reason;
        r.created_unix = t;
        r.automatic = true;
        return r;
    };
    for (int i = 0; i < 5; ++i) s.restore.push_back(mk(("m" + std::to_string(i)).c_str(), "Before installing Merged textures (made by the manager)", "merge", (now / 60) * 60 - 1800 + 20 + i));   // inside one minute, whatever the clock says
    s.restore.push_back(mk("a", "Before installing Weapons", "install", now - 7200));
    const std::string html = view_screen(s, l);
    CHECK(html.find("Before ") == std::string::npos);                       // nothing of the stored English shows
    CHECK(html.find("Merged textures") == std::string::npos);               // and neither does the merged pack's folder name
    CHECK(html.find("Antes de instalar") != std::string::npos);
    CHECK(html.find("5 pontos") != std::string::npos);                      // five in one minute: one row
    size_t rows = 0;
    for (size_t at = html.find("class=\"rp"); at != std::string::npos; at = html.find("class=\"rp", at + 1)) ++rows;
    CHECK(rows <= 4);                                                       // the rows (and their inner parts), not seven
    CHECK_EQ(s.restore.size(), size_t(6));                                  // nothing was deleted
    // the folded row goes back to the OLDEST of its five points (the state before that batch), never the newest
    CHECK(html.find("rpgo|4") != std::string::npos);
    CHECK(html.find("rpgo|0") == std::string::npos && html.find("rpgo|1") == std::string::npos);
    CHECK(html.find("volta ao mais antigo") != std::string::npos);
}

TEST(the_combined_pack_has_a_short_plain_name_everywhere) {
    Localizer l = load_loc();
    CHECK(l.tr("merged.short") == "Mods combinados");
    l.set_language("en");
    CHECK(l.tr("merged.short") != "merged.short");
}

TEST(the_library_says_what_stays_online_and_how_to_play_with_friends) {
    Localizer l = load_loc();
    AppState s;
    s.screen = Screen::Library;
    ModRow m;
    m.name = "Looks";
    m.on = true;
    m.online = true;
    s.lib.mods = {m};
    s.sel = "Looks";
    std::string h = view_screen(s, l);
    CHECK(h.find("Servidor padr\xC3\xA3o liberado") != std::string::npos);
    CHECK(h.find("data-act=\"coopshare\"") != std::string::npos);
    CHECK(h.find("Servidor padr\xC3\xA3o") != std::string::npos);
    CHECK(h.find("Sim, online, se todos tiverem o mod") != std::string::npos);
    CHECK(h.find("co-op cont") == std::string::npos);
    s.lib.mods.front().online = false;
    h = view_screen(s, l);
    CHECK(h.find("S\xC3\xB3 no Seamless co-op") != std::string::npos);
    s.lib.mods.clear();
    CHECK(view_screen(s, l).find("coopshare") == std::string::npos);   // nothing to share: no banner
}

// --- the English UI never shows Portuguese from the data layer -----------------------------------------------------------------

TEST(english_ui_shows_no_portuguese_from_the_core_or_the_built_in_entry) {
    Localizer en = load_loc("en");
    Localizer pt = load_loc("pt-BR");
    FixtureBackend be(Fixture::His);
    AppState s;
    ErrorInfo err;
    CHECK(be.load_library(s.lib, err));
    s.screen = Screen::Library;
    s.sel = s.lib.mods.empty() ? std::string() : s.lib.mods.front().name;
    bool ok = false;
    s.ex.view = fixture_catalog(&ok);
    s.ex.loaded = true;
    s.ex.ps3_only = false;
    const char* portuguese[] = {"esconde", "Incluído", "Tradução PT-BR", " arquivo(s)", "não são usados", "o jogo usa só", "Nada a combinar"};
    for (const ModRow& m : s.lib.mods) {          // every mod's side panel, every hint the core made
        s.sel = m.name;
        const std::string h = std::regex_replace(view_screen(s, en), std::regex("=\"[^\"]*\"|mods\\\\[^<]*"), "");   // attributes carry keys and the folder path shows the real folder name: neither is translated text
        for (const char* w : portuguese) { if (h.find(w) != std::string::npos) std::printf("    leak \"%s\" in the panel of %s\n", w, m.name.c_str()); CHECK(h.find(w) == std::string::npos); }
    }
    s.screen = Screen::Explore;
    const std::string ex = std::regex_replace(view_screen(s, en), std::regex("=\"[^\"]*\""), "");
    for (const char* w : portuguese) { if (ex.find(w) != std::string::npos) std::printf("    leak \"%s\" in Explore\n", w); CHECK(ex.find(w) == std::string::npos); }
    CHECK(ex.find("Brazilian Portuguese translation") != std::string::npos);
    CHECK(ex.find("Included") != std::string::npos);
    // Portuguese keeps its own names, and the key (folder, id, installed state) is the same in both
    const std::string exp = view_screen(s, pt);
    CHECK(exp.find("Tradução PT-BR") != std::string::npos);
    CHECK(exp.find("Incluído") != std::string::npos);
    CHECK(display_name(en, "Tradução PT-BR") == "Brazilian Portuguese translation");
    CHECK(display_name(pt, "Tradução PT-BR") == "Tradução PT-BR");
}

// --- where "Install" goes: a row knows its source --------------------------------------------------------------------

namespace {

CatalogRow source_row(const char* id, const char* kind, const char* source, int64_t nexus_mod = 0) {
    CatalogRow r;
    r.id = id;
    r.name = std::string("Example ") + id;
    r.folder_name = r.name;
    r.kind = kind;
    r.source = source;
    r.nexus_mod_id = nexus_mod;
    r.installable = true;
    r.detail_loaded = true;
    if (nexus_mod) r.variants = {CatalogVariantRow{}};
    if (nexus_mod) r.variants[0].id = "f1", r.variants[0].label = "Main file", r.variants[0].file_id = 11;
    return r;
}

}  // namespace

TEST(ui_install_asks_for_the_nexus_sign_in_only_for_a_mod_on_nexus) {
    const CatalogRow builtin = source_row("ptbr", "generated", "Incluído"), custom = source_row("my-fog", "github", "GitHub"),
                     listed = source_row("listed-nexus", "nexus", "Nexus"), found = source_row("nexus-4821", "nexus", "Nexus", 4821);
    CHECK(install_route(builtin) == InstallRoute::Catalog);
    CHECK(install_route(custom) == InstallRoute::Catalog);
    CHECK(install_route(listed) == InstallRoute::Catalog);   // a catalog's entry: the catalog fetches it from Nexus
    CHECK(install_route(found) == InstallRoute::NexusPage);
    CHECK(!install_needs_sign_in(builtin, false));
    CHECK(!install_needs_sign_in(custom, false));
    CHECK(install_needs_sign_in(listed, false));
    CHECK(install_needs_sign_in(found, false));
    for (const CatalogRow* r : {&builtin, &custom, &listed, &found}) CHECK(!install_needs_sign_in(*r, true));

    Localizer l = load_loc();
    for (const bool signed_in : {false, true}) {
        // the button on the card (cinst) and the one in the panel (cinstgo), for a row of each source
        for (const char* action : {"cinst|", "cinstgo|"})
            for (const CatalogRow* r : {&builtin, &custom, &listed, &found}) {
                FixtureBackend fb(Fixture::Library);
                fb.set_nexus_account(signed_in, true);
                App app(fb, l, AppSettings{}, Platform{}, true);
                AppState& s = app.mutable_state();
                s.nexus = fb.nexus_account();
                s.screen = Screen::Explore;
                s.ex.loaded = true;
                (r->from_nexus() ? s.ex.nexus_rows : s.ex.view.rows) = {*r};
                app.dispatch(std::string(action) + r->id);
                app.update(0.05);
                const bool asked = app.state().modal.kind == ModalKind::NexusLogin;
                // "cinstgo" on a catalog entry that points at Nexus leaves the question to the catalog install itself
                if (r->from_nexus() || r->kind != "nexus" || std::string(action) == "cinst|") CHECK_EQ(asked, install_needs_sign_in(*r, signed_in));
                if (r->kind != "nexus") CHECK_EQ(fb.catalog_installs.size(), size_t(1));
                if (r->kind != "nexus") CHECK(fb.nexus_installs.empty());
                if (r->from_nexus()) CHECK(fb.catalog_installs.empty());
                if (r->from_nexus()) CHECK_EQ(fb.nexus_installs.size(), size_t(signed_in ? 1 : 0));
            }
    }
}

// The owner's rule (25/12): Up and Down stay in the panel that has the ring; only Left and Right change the panel.
TEST(ui_nav_a_panel_keeps_up_and_down_and_the_footer_is_not_entered_by_direction) {
    NavGraph g;
    GroupOptions side, foot;
    side.walk_rows = side.confine_down = true;
    foot.no_side_entry = foot.no_dir_entry = true;
    g.begin_rebuild();
    g.add_group("list");
    g.add_group("side", side);
    g.add_group("foot", foot);
    g.add_node("row", "list", {0, 100, 100, 40});
    g.add_node("s1", "side", {200, 100, 50, 20});
    g.add_node("s2", "side", {260, 100, 50, 20});   // beside s1
    g.add_node("s3", "side", {400, 140, 50, 20});   // the next row, far to the right
    g.add_node("f1", "foot", {200, 300, 50, 20});
    g.end_rebuild();
    CHECK(g.focus("s1"));
    CHECK_EQ(g.next_in_group(Dir::Right), std::string("s2"));
    CHECK(g.move(Dir::Down));
    CHECK_EQ(g.focused(), std::string("s3"));
    CHECK(!g.move(Dir::Down));   // the end of the panel: not the footer
    CHECK_EQ(g.focused(), std::string("s3"));
    CHECK(g.next_in_group(Dir::Down).empty());
    CHECK(g.focus("row"));
    CHECK(!g.move(Dir::Down));   // nor from the list
    CHECK(g.focus("f1"));        // Tab and the mouse still reach it
    CHECK(g.focus("s3"));
    g.begin_rebuild();           // the page changed: the ring goes to the page, not to the nearer footer
    g.add_group("list");
    g.add_group("foot", foot);
    g.add_node("row", "list", {0, 100, 100, 40});
    g.add_node("f1", "foot", {400, 160, 50, 20});
    g.end_rebuild();
    CHECK_EQ(g.focused(), std::string("row"));
}

TEST(ui_the_authors_github_name_comes_from_a_github_page_only) {
    CHECK_EQ(github_owner("https://github.com/StarKillerChief/demons-souls-pt-br"), std::string("StarKillerChief"));
    CHECK(github_owner("https://github.com.evil.example/x/y").empty());
    CHECK(github_owner("https://github.com/a%2fb/y").empty());
    CHECK(github_owner("https://www.nexusmods.com/demonssouls/mods/1").empty());
}

TEST(ui_nav_graph_the_footer_is_only_entered_from_above) {
    NavGraph g;
    GroupOptions foot;
    foot.no_side_entry = true;
    g.begin_rebuild();
    g.add_group("main");
    g.add_group("foot", foot);
    g.add_node("a", "main", {0, 0, 40, 40});
    g.add_node("f1", "foot", {100, 30, 40, 40});
    g.add_node("f2", "foot", {200, 30, 40, 40});
    g.end_rebuild();
    g.focus("a");
    CHECK(!g.move(Dir::Right));
    CHECK(g.focus("f1"));
    CHECK(g.move(Dir::Right));   // inside the footer, sideways works as ever
    CHECK_EQ(g.focused(), std::string("f2"));
}

TEST(the_restore_points_do_not_wait_for_the_internet) {
    struct SlowNet : FixtureBackend {
        std::atomic<bool> asked{false}, go{false};
        void hold() {
            asked = true;
            for (int i = 0; i < 1000 && !go; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        bool nexus_search(const NexusQuery& q, NexusPage& p, ErrorInfo& e) override {
            hold();
            return FixtureBackend::nexus_search(q, p, e);
        }
    } be;
    Localizer l = load_loc();
    App app(be, l, AppSettings{}, Platform{}, false);   // the real queues
    const auto until = [&](const std::function<bool()>& f) {
        for (int i = 0; i < 500 && !f(); ++i) {
            app.update(0.01);
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return f();
    };
    app.dispatch("go|explore");
    CHECK(until([&] { return be.asked.load(); }));
    CHECK(!app.state().restore_loaded);
    app.dispatch("go|restore");
    CHECK(until([&] { return app.state().restore_loaded; }));   // Nexus has not answered yet
    CHECK(!app.state().restore.empty());
    CHECK(!app.state().ex.nexus_loaded);
    be.go = true;
    CHECK(until([&] { return app.state().ex.nexus_loaded; }));
}

TEST(a_newer_manager_is_offered_once_when_the_program_opens) {
    Localizer l = load_loc();
    const auto opened = [&](bool offer, const char* version, bool undone = false) {
        FixtureBackend be(Fixture::Library);
        FixtureUpdates up;
        up.answer.manager_version = version;
        AppSettings set;
        set.setup_done = true;
        App app(be, l, set, Platform{}, true);
        app.set_updates(&up);
        app.set_offer_update(offer);
        app.start();
        if (undone) app.show_update_result(false);
        for (int i = 0; i < 5; ++i) app.update(0.05);
        const bool asked = app.state().modal.kind == ModalKind::SelfUpdate;
        if (asked) {
            const std::string html = view_modal(app.state(), l);
            CHECK(html.find("Quer atualizar agora?") != std::string::npos);
            CHECK(html.find("Depois") != std::string::npos);
            app.dispatch("close");
            for (int i = 0; i < 5; ++i) app.update(0.05);
            CHECK(app.state().modal.kind == ModalKind::None);   // "Later" is not asked again
        }
        const std::string strip = view_gamepill(app.state(), l);
        CHECK_EQ(strip.find("selfupd") != std::string::npos, *version != 0);
        if (!*version) CHECK(strip.find("DS Mod Manager 0.1") != std::string::npos);
        CHECK_EQ(up.prepared, 0);
        return asked;
    };
    CHECK(opened(true, "0.2"));
    CHECK(!opened(true, ""));
    CHECK(!opened(false, "0.2"));
    CHECK(!opened(true, "0.2", true));   // it was just tried and undone
}

TEST(ui_requirements_ask_first_and_only_this_mod_leaves_the_others) {
    auto fx = std::make_unique<FixtureBackend>(Fixture::Library);
    FixtureBackend* be = fx.get();
    be->set_nexus_account(true, true);
    Localizer l = load_loc();
    App app(*fx, l, AppSettings{}, Platform{}, true);
    app.mutable_state().nexus = be->nexus_account();
    const auto settle = [&] {
        for (int i = 0; i < 10; ++i) app.update(0.05);
    };
    app.dispatch("go|explore"), settle();
    app.dispatch("bsel|nexus-3096"), settle();
    app.dispatch("cinstgo|nexus-3096"), settle();
    CHECK(app.state().modal.kind == ModalKind::Needs);
    CHECK(be->nexus_installs.empty());   // nothing starts before the answer
    const std::string html = view_modal(app.state(), l);
    CHECK(html.find("DeS-BNDBuild") != std::string::npos);
    CHECK(html.find("reqall") != std::string::npos);
    app.dispatch("reqonly"), settle();
    CHECK(app.state().modal.kind == ModalKind::None);
    CHECK_EQ(be->nexus_installs.size(), size_t(1));
}

TEST(ui_the_first_visit_to_explore_shows_the_nexus_key_steps_once) {
    Localizer l = load_loc();
    const auto visit = [&](AppSettings set, bool signed_in, int* saves) {
        FixtureBackend be(Fixture::Library);
        be.set_nexus_account(signed_in, false);
        App app(be, l, set, Platform{}, true);
        app.settings_save = [&](const AppSettings& s) {
            set = s;
            ++*saves;
        };
        app.set_offer_nexus(true);
        app.start();
        const auto settle = [&] {
            for (int i = 0; i < 10; ++i) app.update(0.05);
        };
        settle();
        CHECK(app.state().modal.kind == ModalKind::None);   // not over the Library
        app.dispatch("go|explore"), settle();
        const bool opened = app.state().modal.kind == ModalKind::NexusLogin;
        if (opened) {
            app.dispatch("close"), settle();
            CHECK(app.state().modal.kind == ModalKind::None);
            app.dispatch("go|lib"), settle();
            app.dispatch("go|explore"), settle();
            CHECK(app.state().modal.kind == ModalKind::None);   // cancelled: entering again does not ask
            std::string only_nexus;
            for (const auto& r : app.state().ex.nexus_rows)
                if (only_nexus.empty() && r.installable && !installed_row_of(app.state(), r)) only_nexus = r.id;
            CHECK(!only_nexus.empty());
            app.dispatch("cinst|" + only_nexus), settle();
            CHECK(app.state().modal.kind == ModalKind::NexusLogin);   // Install on a mod that is only on Nexus asks again
        }
        return opened;
    };
    AppSettings set;
    set.setup_done = true;
    int saves = 0;
    CHECK(visit(set, false, &saves));
    CHECK(saves >= 1);
    CHECK(!visit(set, true, &saves));   // signed in already
    set.nexus_offered = true;
    CHECK(!visit(set, false, &saves));   // seen in another run
}

TEST(ui_a_nexus_page_with_a_github_version_installs_that_one_without_an_account) {
    ExploreState ex;
    CatalogRow page, ours;
    page.id = "nexus-77", page.kind = "nexus", page.nexus_mod_id = 77, page.installable = true;
    ours.id = "same-mod", ours.kind = "github", ours.same_as_nexus = 77, ours.installable = true, ours.certified = true;
    ex.nexus_rows = {page};
    CHECK(github_twin(ex, page) == nullptr);   // only on Nexus
    ex.view.rows = {ours};
    const CatalogRow* t = github_twin(ex, page);
    CHECK(t && t->id == "same-mod");
    CHECK(github_twin(ex, ours) == nullptr);
    ex.view.rows.front().certified = false;   // a list the player added says so of itself: the Nexus page stays the Nexus page
    CHECK(github_twin(ex, page) == nullptr);
    ex.view.rows = {ours};
    CHECK(!install_needs_sign_in(*t, false));
    auto d = desmm::parse_catalog_index(R"({"schema":1,"mods":[{"id":"same-mod","name":"Same","same_as_nexus":77,"source":{"kind":"github","repo":"o/r"}}]})", "x");
    CHECK_OK(d);
    CHECK_EQ(catalog_row_of(d->entries.front(), d.value()).same_as_nexus, int64_t(77));
}

TEST(ui_the_quick_menu_always_has_both_update_lines) {
    Localizer l = load_loc();
    FixtureBackend be(Fixture::Library);
    SetupInfo si = be.setup_info();
    si.version = "0.2.2";
    be.set_setup_override(si);
    FixtureUpdates up;
    up.answer.game_ok = up.answer.manager_ok = true;
    up.answer.game_version = "0.2.2";
    AppSettings set;
    set.setup_done = true;
    App app(be, l, set, Platform{}, true);
    app.set_updates(&up);
    app.start();
    const auto settle = [&] {
        for (int i = 0; i < 5; ++i) app.update(0.05);
    };
    settle();
    const auto quick = [&] {
        app.on_pad_button(PadButton::Start, true, PadFamily::PS5), app.on_pad_button(PadButton::Start, false, PadFamily::PS5), settle();
        CHECK(app.state().modal.kind == ModalKind::Quick);
        return view_modal(app.state(), l);
    };
    std::string html = quick();
    CHECK(html.find("Verificar atualização do Soulbrandt") != std::string::npos);
    CHECK(html.find("Verificar atualização do DS Mod Manager") != std::string::npos);
    app.dispatch("quick|updgame"), settle();
    CHECK(app.state().modal.kind == ModalKind::None);
    CHECK(app.state().toast.find("0.2.2") != std::string::npos);
    app.dispatch("quick|updmm"), settle();
    CHECK(app.state().toast.find("Mod Manager já está") != std::string::npos);
    up.answer.game_ok = false, up.answer.game_version.clear();   // offline: never "you are up to date"
    app.dispatch("updgame"), settle();
    CHECK(app.state().toast.find("internet") != std::string::npos);
    up.answer.game_ok = true, up.answer.game_version = "0.2.3";   // found by asking: its window opens
    app.dispatch("updgame"), settle();
    CHECK(app.state().modal.kind == ModalKind::SoulbrandtUpdate);
    app.dispatch("close"), settle();
    html = quick();
    CHECK(html.find("Atualizar Soulbrandt para 0.2.3") != std::string::npos);
    CHECK(html.find("Verificar atualização do DS Mod Manager") != std::string::npos);
    app.dispatch("close"), settle();
    // the strip: held Back is Soulbrandt's update, a tap stays what it was
    const auto hold = [&](int frames) {
        app.on_pad_button(PadButton::Back, true, PadFamily::PS5);
        for (int i = 0; i < frames; ++i) app.update(0.05);
        app.on_pad_button(PadButton::Back, false, PadFamily::PS5);
        settle();
        const ModalKind k = app.state().modal.kind;
        app.dispatch("close"), settle();
        return k;
    };
    CHECK(hold(16) == ModalKind::SoulbrandtUpdate);
    CHECK(hold(9) == ModalKind::None);       // given up half way
    CHECK(hold(2) == ModalKind::PcPick);
    up.answer.manager_version = "0.9";
    app.dispatch("updmm"), settle();
    CHECK(app.state().modal.kind == ModalKind::SelfUpdate);
    app.dispatch("close"), settle();
    CHECK(hold(2) == ModalKind::SelfUpdate);
    CHECK(hold(16) == ModalKind::SoulbrandtUpdate);
}

TEST(ui_a_page_without_a_file_is_not_called_a_wrong_kind_of_file) {
    Localizer l = load_loc();
    ErrorInfo e;
    e.code = int(desmm::ErrorCode::NothingToInstall);
    CHECK(error_text(l, e).find("tipo de arquivo") == std::string::npos);
    CHECK(error_text(l, e).find("página") != std::string::npos);
    e.code = int(desmm::ErrorCode::NeedsNewerManager);
    CHECK(error_text(l, e).find("mais nova") != std::string::npos);
}

TEST(ui_a_program_from_outside_nexus_leads_to_the_page_of_the_mod_that_asks_for_it) {
    auto fx = std::make_unique<FixtureBackend>(Fixture::Library);
    fx->prepare_requirement_screen("req-outside");
    fx->set_nexus_account(true, true);
    Localizer l = load_loc();
    App app(*fx, l, AppSettings{}, Platform{}, true);
    app.mutable_state().nexus = fx->nexus_account();
    const auto settle = [&] {
        for (int i = 0; i < 10; ++i) app.update(0.05);
    };
    for (const char* step : {"go|explore", "bsel|nexus-3096", "cinstgo|nexus-3096"}) app.dispatch(step), settle();
    CHECK(app.state().modal.kind == ModalKind::Needs);
    const std::string html = view_modal(app.state(), l);
    CHECK(html.find("ReShade") != std::string::npos);
    CHECK(html.find("reqpage|3096") != std::string::npos);
}

TEST(ui_another_mod_manager_cannot_be_installed_as_a_mod) {
    auto fx = std::make_unique<FixtureBackend>(Fixture::Library);
    fx->prepare_requirement_screen("req-manager");
    fx->set_nexus_account(true, true);
    Localizer l = load_loc();
    App app(*fx, l, AppSettings{}, Platform{}, true);
    app.mutable_state().nexus = fx->nexus_account();
    for (const char* step : {"go|explore", "bsel|nexus-174"}) {
        app.dispatch(step);
        for (int i = 0; i < 10; ++i) app.update(0.05);
    }
    const std::string html = view_screen(app.state(), l);
    CHECK(html.find("nexus-174") != std::string::npos);
    for (const char* act : {"cinstgo|nexus-174", "nxrec|nexus-174", "nxf|nexus-174", "inst|nexus-174"}) CHECK(html.find(act) == std::string::npos);
}


#ifdef _WIN32
namespace {
int g_spy_calls = 0;
bool spy_shell(const wchar_t*, const wchar_t*) { return ++g_spy_calls > 0; }
}  // namespace

// A test run must never reach the system's opener: the spy stands where ShellExecute is.
TEST(test_modes_record_instead_of_opening_anything_outside) {
    namespace ui = desmm::ui;
    for (const char* o : {"--fake-net", "--snapshot", "--bench", "--input-script"}) CHECK(ui::is_test_option(o));
    CHECK(!ui::is_test_option("--nxm"));
    const ui::ShellOpen old = ui::set_shell_open(spy_shell);
    ui::reset_external_opens();
    g_spy_calls = 0;
    CHECK(ui::open_url("https://example.invalid/a"));   // not blocked: the spy is wired where the real call would be
    CHECK_EQ(g_spy_calls, 1);
    ui::block_external_opens();
    CHECK(ui::open_url("https://example.invalid/b"));
    CHECK(ui::open_folder("C:/nowhere"));
    CHECK(ui::reveal_file("C:/nowhere/x.zip"));
    CHECK_EQ(g_spy_calls, 1);
    CHECK_EQ(ui::external_opens().size(), size_t(3));
    if (ui::external_opens().empty()) return;
    CHECK_EQ(ui::external_opens()[0], std::string("url https://example.invalid/b"));
    CHECK(!ui::open_url("file:///C:/x"));   // still refused, and not recorded
    CHECK_EQ(ui::external_opens().size(), size_t(3));
    ui::set_shell_open(old);
}

// A new opener cannot slip past the gate: the shell is called in one place of the window's code only.
TEST(test_modes_only_platform_ui_calls_the_shell) {
    int calls = 0;
    for (const auto& e : std::filesystem::recursive_directory_iterator(std::filesystem::path(DESMM_SOURCE_DIR) / "src")) {
        if (!e.is_regular_file()) continue;
        std::ifstream f(e.path(), std::ios::binary);
        const std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        for (const char* api : {"ShellExecute", "SDL_OpenURL", "SHOpenFolderAndSelectItems", "WinExec(", "_wsystem", "std::system("})
            for (size_t at = s.find(api); at != std::string::npos; at = s.find(api, at + 1)) {
                CHECK_EQ(e.path().filename().string(), std::string("platform_ui.cpp"));
                ++calls;
            }
    }
    CHECK_EQ(calls, 1);
}
#endif

TEST(ui_on_screen_keyboard_types_erases_and_keeps_the_limit) {
    OskState k;
    k.limit = 6;
    CHECK(osk_insert(k, "névoa"));
    CHECK_EQ(k.caret, size_t(5));   // characters, not bytes
    osk_caret(k, -4);
    CHECK(osk_erase(k));
    CHECK_EQ(k.text, std::string("évoa"));
    CHECK_EQ(k.caret, size_t(0));
    CHECK(!osk_erase(k));
    osk_insert(k, "a\nb\tcdefgh");   // a pasted line break is not typed, and the limit cuts the rest
    CHECK_EQ(utf8_length(k.text), size_t(6));
    CHECK(k.text.find('\n') == std::string::npos);
    osk_clear(k);
    CHECK(k.text.empty());
    k.field = OskField::Name;
    CHECK(!k.can_confirm());
    k.field = OskField::Search;
    CHECK(k.can_confirm());   // an empty search shows everything again
}

TEST(ui_on_screen_keyboard_keys_pages_and_movement) {
    OskState k;
    std::set<std::string> seen;
    for (int r = 0; r < kOskRows; ++r)
        for (int c = 0; c < kOskCols; ++c) {
            CHECK_EQ(utf8_length(osk_key(k, r, c)), size_t(1));
            seen.insert(osk_key(k, r, c));
        }
    CHECK_EQ(seen.size(), size_t(kOskRows * kOskCols));
    CHECK_EQ(osk_key(k, 1, 0), std::string("q"));
    k.shift = true;
    CHECK_EQ(osk_key(k, 1, 0), std::string("Q"));
    CHECK_EQ(osk_key(k, 2, 9), std::string("Ç"));
    k.shift = false;
    k.alt = true;
    CHECK_EQ(osk_key(k, 1, 0), std::string("á"));
    k.field = OskField::Address;
    CHECK(osk_key(k, 1, 0) != "á");   // an address needs signs, not accents
    k.row = 1;
    k.col = 0;
    for (int i = 0; i < 4 * (kOskRows + 1); ++i) {   // every direction from everywhere stays on the keyboard
        for (Dir d : {Dir::Up, Dir::Left, Dir::Down, Dir::Right, Dir::Down}) {
            osk_move(k, d);
            CHECK(k.row >= 0 && k.row <= kOskRows && k.col >= 0 && k.col < kOskCols);
        }
    }
    for (auto f : {OskFn::Shift, OskFn::Alt, OskFn::Space, OskFn::Erase, OskFn::Back, OskFn::Go}) CHECK(osk_fn_at(osk_fn_col(f)) == f);
}

TEST(ui_the_keyboard_never_draws_a_key_in_clear) {
    Localizer loc = load_loc();
    AppState s;
    s.osk.open = true;
    s.osk.field = OskField::Key;
    osk_insert(s.osk, "s3cr3tkey");
    CHECK(view_osk(s, loc).find("s3cr3tkey") == std::string::npos);
    s.osk.field = OskField::Search;
    CHECK(view_osk(s, loc).find("s3cr3tkey") != std::string::npos);
    osk_clear(s.osk);
    osk_insert(s.osk, "<b>&");
    CHECK(view_osk(s, loc).find("<b>&") == std::string::npos);
}

TEST(ui_the_video_page_only_loads_youtubes_player) {
    CHECK(video_page_html("jNQXAC9IVRw").find("https://www.youtube-nocookie.com/embed/jNQXAC9IVRw?") != std::string::npos);
    for (const char* bad : {"", "short", "jNQXAC9IVR\"", "jNQXAC9IVRw2", "../../../../a"}) CHECK(video_page_html(bad).empty());
    CHECK(video_frame_allowed("https://www.youtube-nocookie.com/embed/x"));
    for (const char* bad : {"http://www.youtube.com/", "https://youtube.com.evil.example/", "https://evilyoutube.com/", "https://a@www.youtube.com/", "https://www.youtube.com:444/", "file:///c:/x", "javascript:1"}) {
        CHECK(!video_frame_allowed(bad));
        CHECK(!video_link_allowed(bad));
    }
    CHECK(video_link_allowed("https://www.youtube.com/watch?v=jNQXAC9IVRw"));
    CHECK(video_link_allowed("https://youtu.be/jNQXAC9IVRw"));
}
