// SPDX-License-Identifier: MIT
// The window's Nexus parts that need no renderer: picture decoding, the Explore views for Nexus mods, the account and
// website-download modals, the share-code box and the fixture Backend's made-up Nexus. Synthetic data only.
#include "ui/views_requirements.hpp"
#include <array>
#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>

#include "desmm/collection.hpp"
#include "helpers.hpp"
#include "ui/backend_fixture.hpp"
#include "ui/catalog_rows.hpp"
#include "ui/compat_ui.hpp"
#include "ui/image_decode.hpp"
#include "ui/loc.hpp"
#include "ui/views.hpp"
#include "ui/views_updates.hpp"
#include "ui/views_catalog.hpp"
#include "ui/views_detail.hpp"

using namespace desmm::ui;

namespace {

Localizer loc_of(const char* lang = "pt-BR") {
    Localizer l;
    l.set_fallback("en");
    CHECK(l.load_dir(fs::path(DESMM_SOURCE_DIR) / "assets" / "lang") >= 2);
    l.set_language(lang);
    return l;
}

bool has(const std::string& h, const std::string& needle) { return h.find(needle) != std::string::npos; }

CatalogRow nx_row(int64_t id, const std::string& name, const std::string& thumb = {}) {
    CatalogRow r;
    r.id = "nexus-" + std::to_string(id);
    r.nexus_mod_id = id;
    r.name = name;
    r.author = "Autora";
    r.description = "Resumo do mod.";
    r.category = "visual";
    r.kind = "nexus";
    r.source = "Nexus";
    r.online = "unknown";
    r.installable = true;
    r.downloads = 1234;
    r.size = 4 << 20;
    r.version = "1.2";
    r.thumb = thumb;
    r.page_url = "https://www.nexusmods.com/demonssouls/mods/" + std::to_string(id);
    r.swatch = 0x303030;
    return r;
}

CatalogVariantRow file(int64_t id, const std::string& label, bool optional, bool primary = false, bool unsupported = false) {
    CatalogVariantRow v;
    v.id = "f" + std::to_string(id);
    v.file_id = id;
    v.label = label;
    v.optional = optional;
    v.recommended = primary;
    v.unsupported = unsupported;
    v.size = 1 << 20;
    v.version = "1.0";
    return v;
}

AppState nx_state() {
    AppState s;
    s.screen = Screen::Explore;
    s.ex.loaded = true;
    s.ex.nexus_loaded = true;
    s.ex.nexus_total = 1;
    s.nexus.signed_in = true;
    s.nexus.user_known = true;
    s.nexus.name = "Jogador";
    s.nexus.premium = true;
    s.nexus.handler_supported = true;
    CatalogRow r = nx_row(91, "Névoa de teste (exemplo)", "ab12.jpg");
    r.detail_loaded = true;
    r.variants = {file(911, "Pacote principal", false, true), file(912, "Versão leve", false), file(913, "Céu limpo", true), file(914, "Texturas antigas", true, false, true)};
    s.ex.nexus_rows = {r};
    s.ex.sel = "nexus-91";
    return s;
}

}  // namespace

// ------------------------------------------------------------------------------------------------------ pictures

TEST(ui_pictures_of_nexus_mods_decode_from_webp_the_format_its_servers_send) {
    th::TempDir tmp;
    static const unsigned char kWebp[] = {0x52,0x49,0x46,0x46,0x1e,0x00,0x00,0x00,0x57,0x45,0x42,0x50,0x56,0x50,0x38,0x4c,0x11,0x00,0x00,0x00,0x2f,0x07,0xc0,0x01,0x00,0x07,0x50,0x8f,0x22,0xd7,0xa3,0xff,0x81,0x88,0xe8,0x7f,0x00,0x00};   // an 8x8 lossless picture, all (200,30,30)
    th::write_file(tmp / "w.webp", std::string(reinterpret_cast<const char*>(kWebp), sizeof kWebp));
    DecodedImage w;
    CHECK(decode_image_file(tmp / "w.webp", w));
    CHECK_EQ(w.w, 8);
    CHECK_EQ(w.h, 8);
    CHECK_EQ(int(w.rgba[0]), 200);
    CHECK_EQ(int(w.rgba[1]), 30);
    std::string cut(reinterpret_cast<const char*>(kWebp), sizeof kWebp / 2);
    th::write_file(tmp / "cut.webp", cut);
    DecodedImage c;
    CHECK(!decode_image_file(tmp / "cut.webp", c));
}

TEST(ui_pictures_of_nexus_mods_decode_from_jpeg_and_png_and_nothing_else) {
    th::TempDir tmp;
    const auto px = synthetic_picture(64, 36, 0x203050, 0xc0a060);
    const fs::path jpg = tmp / "a.jpg", png = tmp / "b.png";
    CHECK(write_image_file(jpg, 64, 36, px, true));
    CHECK(write_image_file(png, 64, 36, px, false));
    DecodedImage a, b;
    CHECK(decode_image_file(jpg, a));
    CHECK(decode_image_file(png, b));
    CHECK_EQ(a.w, 64);
    CHECK_EQ(a.h, 36);
    CHECK_EQ(b.rgba.size(), size_t(64 * 36 * 4));
    // the PNG is exact; the JPEG is close (lossy)
    CHECK(b.rgba == px);
    int worst = 0;
    for (size_t i = 0; i < px.size(); ++i) worst = std::max(worst, std::abs(int(a.rgba[i]) - int(px[i])));
    CHECK(worst < 40);
    // not pictures, damaged pictures, nothing
    th::write_file(tmp / "c.jpg", "not a picture at all");
    DecodedImage c;
    CHECK(!decode_image_file(tmp / "c.jpg", c));
    CHECK(!decode_image_file(tmp / "missing.jpg", c));
    std::string cut = th::read_file(png);
    th::write_file(tmp / "d.png", cut.substr(0, cut.size() / 2));
    DecodedImage d;
    (void)decode_image_file(tmp / "d.png", d);   // a cut file must not crash; whether it decodes is stb's business
    th::write_file(tmp / "e.webp", "RIFF\x10\x00\x00\x00WEBPVP8 ");
    CHECK(!decode_image_file(tmp / "e.webp", c));
    CHECK(!write_image_file(tmp / "f.png", 0, 0, {}, false));
}

// ------------------------------------------------------------------------------------------------------ Explore views

TEST(ui_nexus_cards_show_the_picture_and_the_source) {
    Localizer l = loc_of();
    AppState s = nx_state();
    s.ex.nexus_rows.push_back(nx_row(92, "Sem foto (exemplo)"));
    const std::string h = explore_grid_html(s, l);
    CHECK(has(h, "decorator:image(nxthumb-ab12.jpg cover center center)"));        // the downloaded picture over the colour
    CHECK(has(h, "background-color:#303030"));
    const size_t second = h.find("Sem foto");
    CHECK(second != std::string::npos);
    CHECK(h.find("nxthumb-", second) == std::string::npos);          // no picture yet: only the flat colour
    CHECK(has(h, ">Nexus<"));
    CHECK(!has(h, "data-act=\"cinst|nexus-91\""));                    // a Nexus card opens the panel: files are installed one by one there
    // a name with odd characters never breaks the style attribute
    s.ex.nexus_rows[0].thumb = "x\"y.jpg";
    CHECK(!has(explore_grid_html(s, l), "image(nxthumb-x\"y"));
}

TEST(ui_the_grid_tells_what_nexus_is_doing) {
    Localizer l = loc_of();
    AppState s = nx_state();
    s.ex.nexus_total = 40;
    CHECK(has(explore_grid_html(s, l), "data-act=\"nxmore\""));      // more pages exist
    CHECK(has(explore_grid_html(s, l), "Mostrar mais 24 mods (1 de 40)"));
    s.ex.nexus_total = 1;
    CHECK(!has(explore_grid_html(s, l), "nxmore"));
    s.ex.nexus_loading = true;
    CHECK(has(explore_grid_html(s, l), "Carregando mods do Nexus"));
    s.ex.nexus_loading = false;
    s.ex.nexus_error = "O Nexus pediu uma pausa.";
    const std::string e = explore_grid_html(s, l);
    CHECK(has(e, "O Nexus pediu uma pausa."));
    CHECK(has(e, "data-act=\"nxretry\""));
    s.ex.nexus_error.clear();
    s.ex.nexus_stale = true;
    CHECK(has(explore_html(s, l), "cópia salva"));
    // GitHub-only view never shows the Nexus rows
    s.ex.nexus_stale = false;
    s.ex.source = "github";
    CHECK(!has(explore_grid_html(s, l), "Névoa de teste"));
}

TEST(ui_github_catalogs_are_marked_coming_soon_in_the_filter_and_the_catalog_list) {
    Localizer l = loc_of();
    AppState s = nx_state();
    const std::string h = explore_html(s, l);
    CHECK(!has(h, "csrc|github"));                                    // no way to pick it
    CHECK(has(h, "e GitHub"));                               // one quiet line says so
    CHECK(!has(h, "data-act=\"csources\""));                          // the catalog list button does nothing yet
    CHECK(has(h, "data-act=\"fps3\""));                               // the two filters beside the categories
    CHECK(has(h, "data-act=\"fprog\""));
    // typing in the search offers a search on Nexus itself
    s.ex.q = "nevoa";
    CHECK(has(explore_html(s, l), "data-act=\"nxsearch\""));
    s.ex.nexus_q = "nevoa";
    CHECK(!has(explore_html(s, l), "data-act=\"nxsearch\""));
    s.ex.q = "a";
    CHECK(!has(explore_html(s, l), "data-act=\"nxsearch\""));
}

TEST(ui_the_nexus_side_panel_groups_the_files_and_installs_the_chosen_one) {
    Localizer l = loc_of();
    AppState s = nx_state();
    std::string h = explore_html(s, l);
    CHECK(has(h, "ARQUIVOS PRINCIPAIS"));
    CHECK(has(h, "ARQUIVOS OPCIONAIS"));
    CHECK(has(h, "data-act=\"nxf|nexus-91|f911\""));                  // every file has its own Install button
    CHECK(has(h, "data-act=\"nxf|nexus-91|f912\""));
    CHECK(has(h, "data-act=\"nxf|nexus-91|f913\""));
    CHECK(!has(h, "data-act=\"nxf|nexus-91|f914\""));                 // the .7z extra cannot be installed ...
    CHECK(has(h, "ainda não abre aqui"));                             // ... and says why
    CHECK(has(h, "data-act=\"nxrec|nexus-91\""));                     // "install the recommended"
    CHECK(has(h, "recomendada pelo autor"));
    CHECK(has(h, "nxpage|nexus-91"));
    CHECK(has(h, "nxauthor|nexus-91"));
    CHECK(has(h, "nxthumb-ab12.jpg"));                                // the panel shows the picture too
    // a free account is told how the download works
    s.nexus.premium = false;
    CHECK(has(explore_html(s, l), "Conta gratuita"));
    // a mod whose only main file is a .7z: no install button, the way out instead
    s = nx_state();
    s.ex.nexus_rows[0].variants = {file(921, "Tudo", false, true, true)};
    h = explore_html(s, l);
    CHECK(!has(h, "nxrec|nexus-91"));
    CHECK(!has(h, "data-act=\"nxf|nexus-91|f921\""));
    // files not fetched yet / not signed in / failed
    s = nx_state();
    s.ex.nexus_rows[0].variants.clear();
    s.ex.nexus_rows[0].detail_loaded = false;
    CHECK(has(explore_html(s, l), "Carregando os arquivos"));
    s.ex.nexus_rows[0].detail_loaded = true;
    s.ex.nexus_rows[0].files_note = "signin";
    s.nexus.signed_in = false;
    h = explore_html(s, l);
    CHECK(has(h, "Entre no Nexus para ver os arquivos"));
    CHECK(has(h, "data-act=\"nxlogin\""));
    CHECK(!has(h, "cinstgo|nexus-91"));
    s = nx_state();
    s.ex.nexus_rows[0].files_note = "error: sem rede";
    CHECK(has(explore_html(s, l), "nxdetail|nexus-91"));
}

TEST(ui_see_in_the_library_is_right_under_installed) {
    Localizer l = loc_of();
    AppState s = nx_state();
    s.ex.nexus_rows[0].variants = {file(921, "Um", false), file(922, "Dois", false)};
    ModRow m;
    m.name = "Névoa de teste (exemplo)";
    m.catalog = "nexus-91";
    m.nexus_file_id = 921;
    m.on = true;
    s.lib.mods = {m};
    const std::string h = explore_html(s, l), see = "data-act=\"viewlib|Névoa de teste (exemplo)\"";
    const size_t done = h.find("rm|Névoa de teste (exemplo)"), at = h.find(see), other = h.find("nxf|nexus-91|f922");
    CHECK(done != std::string::npos && at != std::string::npos && other != std::string::npos);
    CHECK(done < at && at < other);                       // in the installed file's own row
    CHECK(h.find(see, at + 1) == std::string::npos);      // and only there
}

TEST(ui_the_side_panel_follows_the_install_waiting_and_installed_states) {
    Localizer l = loc_of();
    AppState s = nx_state();
    s.ex.waiting.insert("nexus-91");
    std::string h = explore_html(s, l);
    CHECK(has(h, "Esperando o seu clique em"));
    CHECK(has(h, "nxwaitstop|nexus-91"));
    CHECK(!has(h, "cinstgo|nexus-91"));
    s.ex.waiting.clear();
    Job j;
    j.id = 3;
    j.kind = "catalog";
    j.key = "nexus-91";
    j.mod = "Névoa de teste (exemplo)";
    j.percent = 58;
    j.step = "download";
    s.jobs = {j};
    h = explore_html(s, l);
    CHECK(has(h, "width:58%"));
    CHECK(has(h, "cancel|3"));
    s.jobs.clear();
    ModRow m;
    m.name = "Névoa de teste (exemplo)";
    m.catalog = "nexus-91";
    m.on = true;
    m.update = "1.3";
    s.lib.mods = {m};
    h = explore_html(s, l);
    CHECK(has(h, "viewlib|Névoa de teste (exemplo)"));
    CHECK(has(h, "upd|Névoa de teste (exemplo)"));
    CHECK(!has(h, "cinstgo|nexus-91"));
    // the new version is another file of the page, not installed yet: the panel still says "Update", not "Install"
    s.nexus.signed_in = true;
    for (auto& r : s.ex.nexus_rows)
        if (r.id == "nexus-91") {
            CatalogVariantRow v;
            v.id = "f7", v.file_id = 7, v.recommended = true;
            r.detail_loaded = true;
            r.variants = {v};
        }
    s.lib.mods[0].nexus_file_id = 6;
    s.ex.sel = "nexus-91";
    h = explore_side_html(s, l);
    CHECK(has(h, "class=\"instrow\"") && has(h, "upd|Névoa de teste (exemplo)") && !has(h, "nxrec|nexus-91"));
    s.lib.mods[0].update.clear();
    h = explore_side_html(s, l);
    CHECK(!has(h, "upd|") && has(h, "nxrec|nexus-91"));
}

// ------------------------------------------------------------------------------------------------------ modals

TEST(ui_the_login_modal_is_honest_about_the_test_build_and_never_holds_the_key) {
    Localizer l = loc_of();
    AppState s = nx_state();
    s.nexus = NexusAccount{};
    s.nexus.handler_supported = true;
    s.modal.kind = ModalKind::NexusLogin;
    std::string h = view_modal(s, l);
    CHECK(has(h, "A chave é só para esta versão de teste. Quando o Nexus aprovar, você entra direto pelo site."));
    CHECK(has(h, "type=\"password\""));                               // typed keys are not shown
    CHECK(has(h, "id=\"modal-input\""));
    CHECK(has(h, "value=\"\""));
    CHECK(has(h, "nxlogingo"));
    CHECK(has(h, "nxkeypage"));
    CHECK(!has(h, "nxkeypersonal"));                                 // one button opens the key's page, not two to the same place
    CHECK(has(h, "nxpaste"));
    CHECK(has(h, "Não envie a sua chave para ninguém"));
    CHECK(h.find("nxkeypage") < h.find("Copie a chave") && h.find("Copie a chave") < h.find("modal-input"));   // each control sits in its own step
    CHECK(!has(h, "ic-folder"));                                      // a folder means something local: no folder icon on a website link
    CHECK(!has(h, "nxsso"));                                          // no slug, no browser sign-in
    CHECK(!has(h, "nxlogout"));
    CHECK(!has(h, "nxhandler"));                                      // the links of the site come after connecting, not in the way of it
    // with a note from a failed attempt
    s.modal.note = "O Nexus não aceitou essa chave.";
    CHECK(has(view_modal(s, l), "O Nexus não aceitou essa chave."));
    // with a client id from Nexus there is one way in, its website: no key is asked for
    s.nexus.sso_available = true;
    h = view_modal(s, l);
    CHECK(has(h, "nxsso"));
    CHECK(!has(h, "type=\"password\""));
    CHECK(has(h, "O Nexus não aceitou essa chave."));                 // what went wrong is still said
    s.nexus_waiting = true;
    h = view_modal(s, l);
    CHECK(has(h, "nxssostop"));
    CHECK(!has(h, "\"nxsso\""));
    // signed in: who, Premium or free, and a way out; the key box is gone
    s = nx_state();
    s.modal.kind = ModalKind::NexusLogin;
    h = view_modal(s, l);
    CHECK(has(h, "Conectado como Jogador"));
    CHECK(has(h, "Premium"));
    CHECK(has(h, "nxlogout"));
    CHECK(has(h, "nxhandler|on"));                                    // never pre-ticked
    CHECK(has(h, "sem pedir permissão de administrador"));
    CHECK(!has(h, "type=\"password\""));
    s.nexus.premium = false;
    s.nexus.hourly_remaining = 90;
    s.nexus.hourly_limit = 100;
    h = view_modal(s, l);
    CHECK(has(h, "conta gratuita"));
    CHECK(has(h, "restam 90 de 100"));
    // the nxm handler: ours (with the way back), someone else's, none
    s.nexus.handler_ours = true;
    s.nexus.handler_registered = true;
    h = view_modal(s, l);
    CHECK(has(h, "nxhandler|off"));
    CHECK(!has(h, "nxhandler|on"));
    s.nexus.handler_ours = false;
    h = view_modal(s, l);
    CHECK(has(h, "Hoje os links do Nexus abrem em outro programa"));
    s.nexus.handler_other = "\"C:\\Modding\\The Best of Times\\nxmhandler.exe\" \"%1\"";
    h = view_modal(s, l);
    CHECK(has(h, "Hoje os links do Nexus abrem em Mod Organizer 2 (nxmhandler.exe). Ao ligar, eles passam a abrir no Mod Manager; desligar devolve para Mod Organizer 2 (nxmhandler.exe)."));
    CHECK(has(h, "nxhandler|on"));
    s.nexus.handler_registered = false;
    CHECK(!has(view_modal(s, l), "Hoje os links"));                       // nobody has them: no warning
    CHECK(has(h, "nxhandler|on"));
    s.nexus.handler_supported = false;
    CHECK(has(view_modal(s, l), "não deixa o Mod Manager abrir links"));
}

TEST(ui_the_website_download_modal_has_two_honest_variants) {
    Localizer l = loc_of();
    AppState s = nx_state();
    s.modal.kind = ModalKind::NexusSite;
    s.modal.arg = "nexus-91";
    s.modal.install_name = "Névoa de teste (exemplo)";
    s.modal.input = "https://www.nexusmods.com/demonssouls/mods/91?tab=files&file_id=911";
    s.modal.pick = 1;   // the page has the button
    std::string h = view_modal(s, l);
    CHECK(has(h, "Mod Manager Download"));
    CHECK(has(h, "nxsiteopen|nexus-91"));
    CHECK(has(h, "nxhandler|on|keep"));                               // offered because this program is not the handler yet
    CHECK(!has(h, "nxinstfile"));
    s.nexus.handler_ours = true;
    CHECK(!has(view_modal(s, l), "nxhandler|on|keep"));
    CHECK(has(view_modal(s, l), "O Mod Manager abre os links"));
    s.modal.pick = 0;   // no button on the page (what the site reports for Demon's Souls today): page + install from file
    h = view_modal(s, l);
    CHECK(has(h, "nxinstfile"));
    CHECK(has(h, "nxsiteopen|nexus-91"));
    CHECK(!has(h, "nxhandler|on|keep"));
    CHECK(has(h, "Instalar do computador"));
}

TEST(ui_the_link_modal_prefills_the_guess_and_shows_problems) {
    Localizer l = loc_of();
    AppState s = nx_state();
    s.modal.kind = ModalKind::NexusLink;
    s.modal.arg = "Meu mod";
    s.modal.input = "https://www.nexusmods.com/demonssouls/mods/91";
    std::string h = view_modal(s, l);
    CHECK(has(h, "value=\"https://www.nexusmods.com/demonssouls/mods/91\""));
    CHECK(has(h, "nxlinkgo"));
    CHECK(has(h, "Meu mod"));
    s.modal.note = "Esse endereço não é de um mod.";
    CHECK(has(view_modal(s, l), "Esse endereço não é de um mod."));
    // the library offers it for a mod that came from a file or a folder, and not for the others
    AppState lib;
    lib.screen = Screen::Library;
    ModRow a, b, c;
    a.name = "De arquivo";
    a.source = "Arquivo";
    b.name = "De pasta";
    b.source = "Pasta";
    c.name = "Do Nexus";
    c.source = "Nexus";
    c.catalog = "nexus-5";
    lib.lib.mods = {a, b, c};
    lib.sel = "De arquivo";
    CHECK(has(view_screen(lib, l), "nxlink|De arquivo"));
    lib.sel = "De pasta";
    CHECK(has(view_screen(lib, l), "nxlink|De pasta"));
    lib.sel = "Do Nexus";
    CHECK(!has(view_screen(lib, l), "nxlink|"));
}

TEST(ui_the_tab_bar_shows_who_is_signed_in_to_nexus) {
    Localizer l = loc_of();
    AppState s = nx_state();
    s.screen = Screen::Library;
    CHECK(has(view_nav(s, l), "Nexus: Jogador"));
    s.nexus.user_known = false;
    CHECK(has(view_nav(s, l), "Nexus: conectado"));
    s.nexus.signed_in = false;
    const std::string h = view_nav(s, l);
    CHECK(has(h, "Entrar no Nexus"));
    CHECK(has(h, "data-act=\"nxlogin\""));
}

TEST(ui_nexus_errors_have_plain_messages_in_both_languages) {
    for (const char* lang : {"pt-BR", "en"}) {
        Localizer l = loc_of(lang);
        ErrorInfo e;
        e.code = 49;
        CHECK(!error_text(l, e).empty());
        CHECK(error_text(l, e).find("message") == std::string::npos);
        e.code = 50;
        CHECK(has(error_text(l, e), std::string(lang) == "en" ? "free account" : "conta gratuita"));
        e.code = 52;
        CHECK(has(error_text(l, e), "Mod Manager Download"));
        e.code = 51;
        e.subject = "30";
        CHECK(has(error_text(l, e), std::string(lang) == "en" ? "30 seconds" : "30 segundos"));
        e.subject = "1800";
        CHECK(has(error_text(l, e), std::string(lang) == "en" ? "30 minutes" : "30 minutos"));
        e.subject = "90";
        CHECK(has(error_text(l, e), std::string(lang) == "en" ? "2 minutes" : "2 minutos"));
    }
}

TEST(ui_the_review_names_the_nexus_page_for_a_mod_that_cannot_be_downloaded) {
    Localizer l = loc_of();
    AppState s;
    s.screen = Screen::Collections;
    s.coll.tab = "install";
    s.coll.review = true;
    s.coll.plan.name = "Visual limpo";
    s.coll.plan.rows = {{"nexus-91", "Névoa de teste (exemplo)", "page", "1.2", "", "", "https://www.nexusmods.com/demonssouls/mods/91"}};
    const std::string h = collections_html(s, l);
    CHECK(has(h, "abra a página"));
    CHECK(has(h, "curlplan|0"));
}

// ------------------------------------------------------------------------------------------------------ the fixture Nexus

TEST(ui_fixture_nexus_searches_pages_and_gates_files_behind_the_key) {
    th::TempDir tmp;
    FixtureBackend fb(Fixture::Library);
    fb.set_thumb_dir(desmm::path_to_utf8(tmp.path() / "thumbs"));
    NexusQuery q;
    NexusPage p;
    ErrorInfo err;
    CHECK(fb.nexus_search(q, p, err));
    CHECK_EQ(p.rows.size(), size_t(6));
    CHECK_EQ(p.total, int64_t(10));
    CHECK(p.rows[0].downloads >= p.rows[1].downloads);
    q.page = 2;
    CHECK(fb.nexus_search(q, p, err));
    CHECK_EQ(p.rows.size(), size_t(4));
    q.page = 1;
    q.text = "NEVOA";                                                  // accent-blind, like the local search
    CHECK(fb.nexus_search(q, p, err));
    CHECK_EQ(p.rows.size(), size_t(1));
    // pictures: JPEG and PNG both appear, and decode
    q.text.clear();
    fb.nexus_search(q, p, err);
    std::set<std::string> exts;
    for (const auto& r : p.rows) {
        const std::string name = fb.nexus_thumb(r.thumb_url);
        CHECK(!name.empty());
        exts.insert(fs::path(name).extension().string());
        DecodedImage img;
        CHECK(decode_image_file(tmp.path() / "thumbs" / name, img));
    }
    CHECK_EQ(exts.size(), size_t(2));
    // files need the key
    NexusDetail d;
    CHECK(fb.nexus_detail(4821, d, err));
    CHECK_EQ(d.row.files_note, std::string("signin"));
    CHECK(d.row.variants.empty());
    NexusAccount acc;
    CHECK(!fb.nexus_sign_in("short", acc).ok);
    CHECK(fb.nexus_sign_in("a-long-enough-test-key", acc).ok);
    CHECK(acc.signed_in);
    CHECK(!acc.premium);
    CHECK(fb.nexus_detail(4821, d, err));
    CHECK_EQ(d.row.variants.size(), size_t(4));
    CHECK(d.row.variants[3].unsupported);
    CHECK(!fb.nexus_detail(1, d, err));
    CHECK(fb.nexus_sign_out(acc).ok);
    CHECK(!acc.signed_in);
}

TEST(ui_fixture_nexus_free_accounts_are_sent_to_the_website_and_premium_installs) {
    FixtureBackend fb(Fixture::Library);
    NexusInstallUi rq;
    rq.mod_id = 1377;
    rq.mod_name = "Fonte maior para legendas (exemplo)";
    rq.main_file = 13771;
    CHECK_EQ(fb.install_nexus(rq, nullptr, nullptr).error.code, 49);       // not signed in
    fb.set_nexus_account(true, false);
    auto free = fb.install_nexus(rq, nullptr, nullptr);
    CHECK(!free.ok);
    CHECK_EQ(free.error.code, 50);                                          // free: the page
    CHECK(!free.related.empty());
    fb.set_nexus_account(true, true);
    LibraryView before;
    ErrorInfo e;
    fb.load_library(before, e);
    auto ok = fb.install_nexus(rq, nullptr, nullptr);
    CHECK(ok.ok);
    LibraryView after;
    fb.load_library(after, e);
    CHECK_EQ(after.mods.size(), before.mods.size() + 1);
    CHECK_EQ(after.mods.back().source, std::string("Nexus"));
    // a download link from the website
    CHECK(fb.install_nexus_link("nxm://demonssouls/mods/1377/files/13771?key=a&expires=9", nullptr, nullptr).ok);
    CHECK(fb.last_nexus_link.find("nxm://") == 0);
    // the nxm handler switch is reversible
    NexusAccount acc;
    CHECK(fb.nexus_set_handler(true, acc).ok);
    CHECK(acc.handler_ours);
    CHECK(fb.nexus_set_handler(false, acc).ok);
    CHECK(!acc.handler_registered);
}

TEST(ui_the_built_in_translation_is_labelled_as_included_and_nexus_mods_as_nexus) {
    desmm::CatalogData d;
    desmm::CatalogEntry e;
    e.id = "ptbr";
    e.name = "Tradução";
    e.source.kind = "generated";
    e.source.generator = "ptbr";
    e.source.repo = "x/y";
    CHECK_EQ(catalog_row_of(e, d).source, std::string("Incluído"));
    desmm::CatalogEntry n;
    n.id = "nx";
    n.name = "N";
    n.source.kind = "nexus";
    n.source.mod_id = 7;
    CHECK_EQ(catalog_row_of(n, d).source, std::string("Nexus"));
    CHECK(catalog_row_of(n, d).installable);
}

TEST(ui_download_errors_say_what_failed_and_not_always_no_internet) {
    for (const char* lang : {"pt-BR", "en"}) {
        Localizer l = loc_of(lang);
        const bool en = std::string(lang) == "en";
        ErrorInfo e;
        e.code = 53;
        CHECK(!has(error_text(l, e), en ? "reach the internet" : "falar com a internet"));
        CHECK(has(error_text(l, e), "Nexus"));
        e.code = 45;
        CHECK(has(error_text(l, e), "Nexus"));
        CHECK(!has(error_text(l, e), en ? "checksum" : "catálogo anunciou"));
        e.code = 42;
        e.message = "The server refused the download of \"x\" (error 403).";
        CHECK(has(error_text(l, e), "403"));
        e.message = "Nexus answered with error 429.";
        CHECK(has(error_text(l, e), "429"));
        e.message = "The download of \"x\" is no longer available on the server.";   // no number in it: still a sentence
        CHECK(!error_text(l, e).empty());
        e.code = 41;
        CHECK(has(error_text(l, e), en ? "reach the internet" : "falar com a internet"));
    }
}

// ------------------------------------------------------------------------------------------------------ compatibility

TEST(ui_explore_filters_read_the_analysis_not_keywords) {
    Localizer l = loc_of();
    AppState s = nx_state();
    CatalogRow ps5 = nx_row(92, "HUD para PS5 (exemplo)");
    ps5.description = "Um HUD só para o remake de PS5.\tA HUD only for the PS5 remake.";
    CatalogRow desp = nx_row(93, "Archstones (exemplo)");
    desp.detail_loaded = true;
    desp.variants = {file(931, "Pacote", false, true)};
    desp.variants[0].file_name = "Archstones (DeSPatcher).zip";
    CatalogRow plain = nx_row(94, "Tradução revisada (exemplo)");
    plain.description = "Texto revisado, parecido com o do remake.\tRevised text, similar to the remake's.";
    s.ex.nexus_rows = {s.ex.nexus_rows[0], ps5, desp, plain};
    s.ex.nexus_total = 4;
    s.ex.ps3_only = false;
    s.ex.hide_programs = false;
    CHECK(visible_catalog_rows(s).size() == 4);
    s.ex.ps3_only = true;
    CHECK(visible_catalog_rows(s).size() == 3);     // the one that says it is only for the PS5 is gone; the page that only compares itself to the remake stays
    for (const CatalogRow* r : visible_catalog_rows(s)) CHECK(r->nexus_mod_id != 92);
    s.ex.hide_programs = true;
    CHECK(visible_catalog_rows(s).size() == 2);     // the DeSPatcher file is gone
    // the page can be wrong: with the filter off it installs like any other, and there is a way to tell us
    s.ex.sel = "nexus-92";
    s.ex.ps3_only = s.ex.hide_programs = false;
    const std::string five = explore_html(s, l);
    CHECK(has(five, "não cita o PS3") && has(five, "ps3wrong|nexus-92") && !has(five, "Não instala aqui"));
    CHECK(has(wrong_ps5_url(s, l, ps5), "issues/new?title=") && has(wrong_ps5_url(s, l, ps5), "mods%2F92"));
    s.ex.sel = "nexus-94";
    CHECK(!has(explore_html(s, l), "ps3wrong"));
    // the panel says it in the analysis's words and does not offer the install
    s.ex.sel = "nexus-93";
    s.ex.hide_programs = false;
    const std::string h = explore_html(s, l);
    // a DeSPatcher mod is not stopped before the download: Install looks inside and adapts it when it can
    CHECK(has(h, "DeSPatcher"));
    CHECK(has(h, "tenta fazer a adaptação"));
    CHECK(!has(h, "Não instala aqui"));
    CHECK(has(h, "nxf|nexus-93|f931") || has(h, "nxrec|nexus-93"));
    // the known ones say it in their own words, before and after
    CatalogRow ba = nx_row(32, "Better Archstones (exemplo)");
    ba.description = "Needs DeSPatcher.exe\tNeeds DeSPatcher.exe";
    s.ex.nexus_rows = {ba};
    s.ex.sel = "nexus-32";
    s.ex.hide_programs = true;
    CHECK(visible_catalog_rows(s).size() == 1);
    const std::string k = explore_html(s, l);
    CHECK(has(k, "Adaptado pelo Mod Manager"));
    CHECK(has(k, "vai fazer a adaptação na instalação"));
}

TEST(ui_a_blocked_package_gets_a_plain_explanation_and_no_install_button) {
    for (const char* lang : {"pt-BR", "en"}) {
        Localizer l = loc_of(lang);
        ErrorInfo e;
        e.code = 80;
        e.subject = "Pacote";
        e.message = "Soulbrandt cannot load this package as it is: it holds an installer.";
        e.detail_pt = "Este mod vem como programa (instalador ou ferramenta) que roda fora do jogo.";
        const std::string t = error_text(l, e);
        CHECK(has(t, std::string(lang) == "en" ? "installer" : "roda fora do jogo"));
        CHECK(has(t, std::string(lang) == "en" ? "Nothing was installed" : "Nada foi instalado"));
    }
    // a convertible mod says Install adapts it, and has no separate convert button
    Localizer l = loc_of();
    AppState s;
    s.screen = Screen::Library;
    ModRow m;
    m.name = "Archstones (exemplo)";
    m.problem = "no_game_files";
    m.reason = "There are no files laid out like the game's folders.";
    m.compat.analysed = m.compat.blocks = m.compat.convertible = true;
    CompatNote n;
    n.kind = "despatcher";
    n.action = "convert";
    n.message_pt = "Este mod foi feito para o programa DeSPatcher.";
    n.button_pt = "Montar a partir do seu jogo";
    m.compat.notes = {n};
    s.lib.mods = {m};
    s.sel = m.name;
    s.stab = "det";
    const std::string h = view_screen(s, l);
    CHECK(has(h, "feito para o programa DeSPatcher"));
    CHECK(!has(h, "Arrume as pastas") && !has(h, "arrume as pastas"));
    CHECK(has(h, "O Mod Manager faz a adaptação"));
    CHECK(!has(h, "Montar a partir do seu jogo"));
}

// ------------------------------------------------------------------------------------------------------ library panel (wave 2)

TEST(ui_the_library_panel_has_reinstall_and_the_mod_page_tab) {
    Localizer l = loc_of();
    AppState s = nx_state();
    s.screen = Screen::Library;
    ModRow m;
    m.name = "Névoa de teste (exemplo)";
    m.catalog = "nexus-91";
    m.source = "Nexus";
    m.on = true;
    m.reinstall_how = "cache";
    s.lib.mods = {m};
    s.sel = m.name;
    s.stab = "det";
    std::string h = view_screen(s, l);
    CHECK(has(h, "reinstall|Névoa de teste (exemplo)"));
    CHECK(has(h, "stab|page"));
    CHECK(has(h, "Página do mod"));
    s.stab = "page";
    h = view_screen(s, l);
    CHECK(has(h, "nxf|nexus-91|f911"));                        // the Explore panel, with each file's own button
    // a hand-placed folder: no Reinstall, and the reason is said; no catalog page: the tab is off
    ModRow folder;
    folder.name = "Pasta solta";
    folder.source = "Pasta";
    folder.reinstall_why = "no_copy";
    s.lib.mods = {folder};
    s.sel = folder.name;
    s.stab = "det";
    h = view_screen(s, l);
    CHECK(!has(h, "reinstall|"));
    CHECK(has(h, "Não há cópia guardada para reinstalar"));
    CHECK(!has(h, "stab|page"));
    CHECK(has(h, "sem página no catálogo"));
}

TEST(ui_the_about_box_holds_the_fog_switch_and_windows_reduced_motion_wins) {
    Localizer l = loc_of();
    AppState s;
    s.modal.kind = ModalKind::About;
    std::string h = view_modal(s, l);
    CHECK(has(h, "fogtog"));
    CHECK(has(h, "switch on\" data-act=\"fogtog"));
    CHECK(has(h, "switch on\" data-act=\"playask"));   // and the way back from "do not ask again"
    s.play_ask = false;
    CHECK(has(view_modal(s, l), "switch\" data-act=\"playask"));
    s.fog_paused = true;
    CHECK(!has(view_modal(s, l), "switch on"));
    s.fog_paused = false;
    s.reduce_motion = true;
    h = view_modal(s, l);
    CHECK(!has(h, "fogtog"));                                 // cannot be started: Windows said no animations
    CHECK(has(h, "Mostrar animações"));
}

TEST(ui_the_nexus_login_modal_has_three_numbered_steps_and_one_button_to_the_page) {
    Localizer l = loc_of();
    AppState s = nx_state();
    s.nexus = NexusAccount{};
    s.nexus.handler_supported = true;
    s.modal.kind = ModalKind::NexusLogin;
    const std::string h = view_modal(s, l);
    CHECK(has(h, "Conectar ao Nexus Mods"));
    CHECK(has(h, "class=\"num\">1</b>") && has(h, "class=\"num\">2</b>") && has(h, "class=\"num\">3</b>"));
    CHECK(has(h, "Abrir a página da chave"));
    CHECK(h.find("ic-globe") != std::string::npos && h.find("ic-globe") == h.rfind("ic-globe"));   // one way to the page, not two
}

TEST(ui_download_errors_offer_the_next_step_as_a_button) {
    Localizer l = loc_of();
    AppState s = nx_state();
    s.modal.kind = ModalKind::Error;
    s.modal.error_row = "nexus-91";
    s.modal.error_retry = "nxf|nexus-91|f911";
    s.modal.error.code = 42;
    s.modal.error.message = "The server refused the download of \"x\" (error 403).";
    std::string h = view_modal(s, l);
    CHECK(has(h, "nxpage|nexus-91"));          // refused: go to the website
    CHECK(has(h, "Baixar pelo site"));
    CHECK(!has(h, "modalretry"));
    s.modal.error.message = "The download of \"x\" is no longer available (error 404).";
    h = view_modal(s, l);
    CHECK(has(h, "Abrir no Nexus"));
    s.modal.error.message = "Nexus answered with error 429.";
    h = view_modal(s, l);
    CHECK(!has(h, "modalretry") && !has(h, "nxpage|"));   // wait, nothing to press but Close
    s.modal.error.code = 45;
    h = view_modal(s, l);
    CHECK(has(h, "modalretry"));               // a bad download: try again
    CHECK(has(h, "Detalhes técnicos"));
}

// --- the combined texture pack and the check's remarks (wave 3) ----------------------------------------------------------

TEST(ui_the_combined_texture_pack_is_a_fixed_row_with_the_why_and_no_handles) {
    Localizer l = loc_of();
    AppState s = nx_state();
    s.screen = Screen::Library;
    ModRow g;
    g.name = "Merged textures (made by the manager)";
    g.made_by_manager = true;
    g.on = true;
    ModRow a;
    a.name = "Mod A";
    a.on = true;
    s.lib.mods = {g, a};
    s.sel = a.name;
    std::string h = view_screen(s, l);
    CHECK(has(h, "Mods combinados"));                    // the name in plain PT-BR, not the folder name
    CHECK(has(h, "feito pelo Mod Manager"));
    CHECK(has(h, "Junta o que dois mods mudam no mesmo arquivo."));     // the one-line why
    CHECK(!has(h, "mv|Merged textures"));                                              // no order arrows
    CHECK(!has(h, "tog|Merged textures"));                                             // no switch
    CHECK(has(h, "mv|Mod A|-1"));                                                      // the others keep theirs
    CHECK(has(h, "tog|Mod A"));
    s.sel = g.name;
    h = view_screen(s, l);
    CHECK(has(h, "feita neste PC") || has(h, "Feito neste PC"));
    CHECK(!has(h, "rm|Merged textures"));                                              // no Uninstall
}

TEST(ui_each_mod_says_how_it_came_in_the_list_and_in_the_details) {
    Localizer l = loc_of();
    AppState s = nx_state();
    s.screen = Screen::Library;
    s.stab = "det";
    ModRow m;
    m.name = "Um mod";
    m.on = true;
    const std::string file = "Instalado de um arquivo do PC (.rar)";
    for (const auto& [arrived, kind, text] : std::vector<std::array<std::string, 3>>{
             {"app", "", "Baixado neste Mod Manager"}, {"file", ".rar", file}, {"folder", "", "Colocado na pasta de mods"}}) {
        m.arrived = arrived;
        m.file_kind = kind;
        s.lib.mods = {m};
        s.sel = m.name;
        const std::string h = view_screen(s, l);
        const size_t first = h.find("<span class=\"tag\">" + text + "</span>");
        CHECK(first != std::string::npos);
        CHECK(h.find(text, first + text.size() + 20) != std::string::npos);   // the line of the details
    }
    s.lib.mods[0].arrived = "";                                               // not known: nothing is claimed
    const std::string h = view_screen(s, l);
    CHECK(!has(h, "Baixado neste") && !has(h, "Colocado na pasta de mods"));
}

TEST(ui_the_checks_remarks_show_in_the_details_with_their_plain_sentences) {
    Localizer l = loc_of();
    AppState s = nx_state();
    s.screen = Screen::Library;
    ModRow m;
    m.name = "Mod com aviso";
    m.on = true;
    m.hints.push_back({"warning", "conflict.hidden_textures", "Parte do que este mod muda fica escondida por outro mod.", "x"});
    m.hints.push_back({"info", "mod.unread_files", "2 arquivo(s) deste mod n\xC3\xA3o s\xC3\xA3o usados pelo jogo.", "y"});
    s.lib.mods = {m};
    s.sel = m.name;
    s.stab = "det";
    std::string h = view_screen(s, l);
    CHECK(has(h, "Parte do que este mod muda fica escondida por outro mod."));
    CHECK(!has(h, "2 arquivo(s) deste mod"));                                          // a plain remark under the facts, the list in Files
    CHECK(has(h, "traz alguns arquivos que o jogo n\xC3\xA3o usa"));
    ModHint covered{"warning", "conflict.hidden_files", "long", "long", "Outro mod", 15, {"Title", "Logo_03"}, true};
    s.lib.mods[0].hints.push_back(covered);
    h = view_screen(s, l);
    CHECK(has(h, "<b>Outro mod</b> esconde 15 arquivos e 2 imagens de <b>Mod com aviso</b>."));
    CHECK(!has(h, "Logo_03"));                                                         // no names here
    CHECK(has(h, "stab|files|go"));
    s.stab = "files";
    h = view_screen(s, l);
    CHECK(has(h, "Title, Logo_03"));
    CHECK(has(h, "2 arquivo(s) deste mod"));
    s.stab = "det";
    CHECK(has(h, "tag cf"));                                                           // a warning marks the row
    ModRow quiet;
    quiet.name = "Mod calmo";
    quiet.hints.push_back({"info", "mod.unread_files", "so info", ""});
    s.lib.mods = {quiet};
    s.sel = quiet.name;
    h = view_screen(s, l);
    CHECK(!has(h, "tag cf\">Aviso"));                                                  // an info remark does not mark the row
}

TEST(ui_one_card_per_nexus_mod_even_when_the_catalogue_and_the_nexus_search_both_list_it) {
    AppState s;
    s.ex.loaded = true;
    s.ex.ps3_only = false;
    CatalogRow a;                      // a catalogue entry that points at Nexus mod 11
    a.id = "nexus-11"; a.kind = "nexus"; a.name = "Boletaria Reborn Graphics Pack"; a.author = "vahellis"; a.nexus_mod_id = 11; a.category = "visual";
    CatalogRow b = a;                  // the same mod from the Nexus search: other spelling, other download count, other id route
    b.author = "Vahellis"; b.id = "nexus-11"; b.downloads = 32384;
    CatalogRow c = a;                  // a different mod with the very same title is NOT the same mod (matched by id, never by title)
    c.id = "nexus-12"; c.nexus_mod_id = 12;
    s.ex.view.rows = {a};
    s.ex.nexus_rows = {b, c};
    auto rows = visible_catalog_rows(s);
    CHECK_EQ(rows.size(), size_t(2));
    CHECK_EQ(rows[0]->author, std::string("vahellis"));   // the catalogue entry wins
    CHECK_EQ(rows[1]->nexus_mod_id, int64_t(12));
}

// A needed mod that could not be installed: the approved window (try again / the chosen mod anyway), and no English in PT-BR.
TEST(ui_failed_requirement_offers_retry_in_the_window_language) {
    desmm::ui::Localizer loc;
    loc.set_fallback("en");
    loc.load_dir(std::filesystem::path(DESMM_SOURCE_DIR) / "assets" / "lang");
    desmm::ui::AppState s;
    s.modal.kind = desmm::ui::ModalKind::Queue;
    desmm::ui::QueueUi& q = s.req.queue;
    q.active = q.failed = true;
    q.total = q.mods = 2;
    q.lines = {{"Font Library", false, "failed", 0, false}, {"Icon Base", true, "pending", 0, false}};
    q.failed_name = "Font Library";
    for (const int code : {21, 42, 80, 14}) {
        q.failed_error.code = code;
        q.failed_error.message = code == 42 ? "The download of \"x\" is no longer available on the server (error 404)." : "An English sentence of the core (error).";
        q.failed_error.hint = "Try something.";
        q.failed_error.subject = "Font Library";
        loc.set_language("pt-BR");
        const std::string h = desmm::ui::requirement_modal_html(s, loc);
        CHECK(h.find("reqretry") != std::string::npos && h.find("reqanyway") != std::string::npos && h.find("reqcancel") != std::string::npos);
        CHECK(h.find("English sentence") == std::string::npos && h.find("no longer") == std::string::npos && h.find("Try something") == std::string::npos);
    }
    s.modal.kind = desmm::ui::ModalKind::QueueManual;   // a picked file that was not taken says why
    s.req.refused = loc.tr("queue.refused_name", {"other.zip", "right.zip"});
    const std::string manual = desmm::ui::requirement_modal_html(s, loc);
    CHECK(manual.find("other.zip") != std::string::npos && manual.find("right.zip") != std::string::npos);
    s.modal.kind = desmm::ui::ModalKind::Queue;
    q.failed_main = true;   // the chosen mod itself failed: "install it anyway" would mean nothing
    CHECK(desmm::ui::requirement_modal_html(s, loc).find("reqanyway") == std::string::npos);
}

TEST(ui_a_failed_download_is_deleted_or_offers_it_and_a_randomizer_has_our_own) {
    using namespace desmm::ui;
    Localizer loc;
    loc.set_fallback("en");
    loc.load_dir(std::filesystem::path(DESMM_SOURCE_DIR) / "assets" / "lang");
    loc.set_language("pt-BR");
    AppState s;
    s.modal.kind = ModalKind::Queue;
    QueueUi& q = s.req.queue;
    q.active = q.failed = q.failed_main = true;
    q.total = q.mods = 1;
    q.lines = {{"A save", true, "failed", 0, false}};
    q.failed_name = "A save";
    q.failed_error.code = 80;
    const auto has = [&](const char* what) { return requirement_modal_html(s, loc).find(what) != std::string::npos; };
    q.failed_final = true, q.failed_file = "deleted";   // it can never work: no other try, and the file is gone
    CHECK(!has("reqretry") && !has("reqdel") && has("reqcancel") && has(loc.tr("fail.file.gone").c_str()));
    CHECK(!has("reqrnd"));
    q.failed_final = false, q.failed_file = "kept";
    CHECK(has("reqretry") && has("reqdel") && has("reqkeep") && !has("reqcancel") && has(loc.tr("fail.file.ask").c_str()));
    q.failed_final = true, q.failed_file = "ask";   // sound, but not for here: the player chooses
    CHECK(!has("reqretry") && has("reqdel") && has("reqkeep"));
    q.failed_file = "theirs";   // the player's own file is never offered for deletion
    CHECK(!has("reqdel"));
    q.failed_name = "DemonsSouls Item Randomiser";
    CHECK(has("reqrnd") && has(loc.tr("fail.rnd").c_str()));
    CHECK(detail::item_randomizer("Item Randomizer") && detail::item_randomizer("Demon's Souls Randomizer") && !detail::item_randomizer("Enemy Randomizer") && !detail::item_randomizer("Storm Ruler"));
    q.failed_final = true, q.total = 3, q.done = 1;   // the others of a collection still can go on
    CHECK(has("reqskip"));
}

TEST(ui_favorites_are_kept_whole_and_have_their_own_filter) {
    using namespace desmm::ui;
    AppState s;
    s.ex.loaded = true;
    CatalogRow a;
    a.id = "nexus-11", a.kind = "nexus", a.name = "Mod\tEleven", a.author = "Someone", a.nexus_mod_id = 11, a.category = "visual", a.downloads = 5, a.swatch = 0x123456, a.description = "Uma descrição";
    CatalogRow b = a;
    b.id = "nexus-12", b.nexus_mod_id = 12, b.name = "Mod Twelve";
    const CatalogRow back = favorite_from_line(favorite_line(a));
    CHECK_EQ(back.id, a.id);
    CHECK_EQ(back.name, std::string("Mod Eleven"));   // no control character gets into the settings file
    CHECK(back.from_nexus() && back.nexus_mod_id == 11 && back.swatch == a.swatch && back.downloads == 5 && back.description == "Uma descrição");
    CHECK(favorite_from_line("broken").id.empty());
    s.ex.nexus_rows = {b};
    s.ex.fav_rows = {back};
    CHECK(is_favorite(s.ex, "nexus-11") && !is_favorite(s.ex, "nexus-12") && !is_favorite(s.ex, ""));
    CHECK_EQ(visible_catalog_rows(s).size(), size_t(1));   // without the filter only what the search brought
    s.ex.category = "fav";
    const auto rows = visible_catalog_rows(s);
    CHECK(rows.size() == 1 && rows[0]->id == "nexus-11");   // shown though no search listed it
    s.ex.nexus_rows = {a, b};
    CHECK_EQ(visible_catalog_rows(s).size(), size_t(1));   // and once when one did
}

TEST(ui_nxm_link_refusals_are_in_the_window_language) {
    desmm::ui::Localizer loc;
    loc.set_fallback("en");
    loc.load_dir(std::filesystem::path(DESMM_SOURCE_DIR) / "assets" / "lang");
    loc.set_language("pt-BR");
    desmm::ui::ErrorInfo e;
    e.code = 1;
    e.subject = "skyrim";
    e.message = "That Nexus link is for another game (skyrim), not Demon's Souls.";
    CHECK(desmm::ui::error_text(loc, e).find("outro jogo (skyrim)") != std::string::npos);
    e.subject = "nxm";
    e.message = "That Nexus link is not one this program can use (too long).";
    CHECK(desmm::ui::error_text(loc, e).find("That Nexus") == std::string::npos);
}

TEST(the_page_and_the_author_shown_are_those_of_the_files) {
    using namespace desmm;
    using desmm::ui::catalog_row_of;
    CatalogEntry e;
    e.id = "x";
    e.author = "FamousAuthor";
    e.homepage = "https://github.com/FamousAuthor/famous-mod";
    e.source.kind = "github";
    e.source.repo = "stranger/other";
    CatalogData d;
    CHECK_EQ(catalog_row_of(e, d).homepage, std::string("https://github.com/stranger/other"));
    CHECK_EQ(catalog_row_of(e, d).author, std::string("stranger"));
    e.certified = true;   // our own list names its authors
    CHECK_EQ(catalog_row_of(e, d).author, std::string("FamousAuthor"));
    e.source.kind = "nexus";
    e.source.mod_id = 44;
    CHECK(catalog_row_of(e, d).homepage.find("/mods/44") != std::string::npos);
}
