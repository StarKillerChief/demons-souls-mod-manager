// SPDX-License-Identifier: MIT
// What the runs in the real game found (2026-12-23): one test per bug. Synthetic files only: no game data.
#include "desmm/manager_json.hpp"
#include "desmm/merge.hpp"
#include "desmm/roots.hpp"
#include "desmm/texmerge.hpp"
#include "helpers.hpp"

using namespace desmm;
using th::Env;
using th::file;
using th::put;

namespace {

// A menu pack with one 512x512 DXT5 picture (Menu00) and one small texture. `paint` marks blocks (x, y) of Menu00.
std::string menu_pack(const std::vector<std::pair<int, int>>& paint, char colour = 'x', char other = 'o') {
    TpfFile f;
    f.header = std::string("TPF\0", 4) + std::string(12, '\0');
    TpfTexture page;
    page.name = "Menu00";
    page.entry = std::string(32, '\0');
    page.data = std::string(512 * 512, '\0');   // all dark, as around the game's reticle
    for (const auto& [x, y] : paint) page.data.replace(size_t(y * 128 + x) * 16, 16, std::string(16, colour));
    TpfTexture small = page;
    small.name = "Title";
    small.data = std::string(64, other);
    f.textures = {page, small};
    return tpf_write(f);
}
const std::pair<int, int> kMark{10, 110}, kOrnament{80, 10};   // a block of the lock-on mark, one of the rest of the page

struct Menus {
    Env env;
    std::unique_ptr<Manager> mgr;
    fs::path usr() const { return env.root.path() / "disc/PS3_GAME/USRDIR"; }
    Menus() {
        put(env.root.path(), "disc/PS3_GAME/PARAM.SFO", "BLUS30443");
        put(usr(), "font/x.bin");
        put(usr(), "msg/x.bin");
        const std::string disc = menu_pack({});
        put(usr(), "menu/menu.tpf", disc);
        put(usr(), "menu/menu.tpf.dcx", dcx_encode_edge(disc));
    }
    void mod(const std::string& name, const std::string& pack) { put(env.mods(), name + "/menu/menu.tpf.dcx", dcx_encode_edge(pack)); }
    Manager& open(const std::vector<OrderEntry>& order = {}) {
        ManagerOptions o = env.options();
        o.locate.game_dir = path_to_utf8(env.root.path() / "disc");
        mgr = std::move(Manager::open(o).value());
        if (!order.empty()) CHECK_OK(mgr->set_order(order));
        return *mgr;
    }
};

bool says(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }

}  // namespace

// Bug 1: "each mod keeps its changes" while the lower mod's reticle was gone.
TEST(ingame_merge_never_promises_a_picture_both_mods_change) {
    Menus g;
    g.mod("Royal HUD", menu_pack({kMark, kOrnament}, 'R'));
    g.mod("Reticle", menu_pack({kMark}, 'r'));
    Manager& m = g.open({{"Royal HUD", true}, {"Reticle", true}});
    auto out = m.merge_apply();
    CHECK_OK(out);
    CHECK(out->action == MergeOutcome::Action::Nothing);   // a combined file would be Royal HUD's own
    CHECK_EQ(out->report.hidden.size(), size_t(1));
    if (out->report.hidden.empty()) return;
    const HiddenContent& h = out->report.hidden[0];
    CHECK(!h.combinable);
    CHECK_EQ(h.winner, std::string("Royal HUD"));
    CHECK_EQ(h.loser, std::string("Reticle"));
    CHECK_EQ(h.textures, (std::vector<std::string>{"Menu00"}));
    CHECK(says(h.message, "lock-on mark") && says(h.message, "Nothing of \"Reticle\"") && says(h.message, "move it above \"Royal HUD\""));
    CHECK(says(h.message_pt, "\"Royal HUD\"") && says(h.message_pt, "suba \"Reticle\""));
}

TEST(ingame_merge_with_the_reticle_on_top_keeps_both_and_names_the_part_that_is_replaced) {
    Menus g;
    g.mod("Reticle", menu_pack({kMark}, 'r'));
    g.mod("Royal HUD", menu_pack({kMark, kOrnament}, 'R'));
    Manager& m = g.open({{"Reticle", true}, {"Royal HUD", true}});
    auto out = m.merge_apply();
    CHECK_OK(out);
    CHECK(out->action == MergeOutcome::Action::Built);
    auto built = tpf_read_file(th::read_file(g.env.mods() / path_from_utf8(out->mod) / "menu/menu.tpf.dcx"));
    CHECK_OK(built);
    const std::string& page = built->find("Menu00")->data;
    CHECK_EQ(page[size_t(kMark.second * 128 + kMark.first) * 16], 'r');
    CHECK_EQ(page[size_t(kOrnament.second * 128 + kOrnament.first) * 16], 'R');
    bool clash = false;
    for (const HiddenContent& h : out->report.hidden)
        if (!h.combinable) {
            clash = true;
            CHECK_EQ(h.winner, std::string("Reticle"));
            CHECK_EQ(h.loser, std::string("Royal HUD"));
            CHECK(says(h.message, "lock-on mark") && !says(h.message, "Nothing of"));
        }
    CHECK(clash);   // Royal HUD's own mark is not in the result, and that is said
}

TEST(ingame_an_uncompressed_twin_is_not_a_conflict) {
    Menus g;
    for (const char* n : {"A", "B"}) put(g.env.mods(), std::string(n) + "/menu/menu.tpf", menu_pack({kMark}, n[0]));
    g.mod("A", menu_pack({kMark}, 'A'));
    g.mod("B", menu_pack({kOrnament}, 'B'));
    Manager& m = g.open({{"A", true}, {"B", true}});
    auto plan = m.merge_plan();
    CHECK_OK(plan);
    CHECK_EQ(plan->items.size(), size_t(1));   // only menu.tpf.dcx, the one the game opens
    for (const HiddenContent& h : plan->hidden)
        for (const std::string& p : h.paths) CHECK_EQ(p, std::string("menu/menu.tpf.dcx"));
}

// Bug 2: "original-textures-dim" was taken for a backup folder.
TEST(ingame_only_a_folder_named_as_a_backup_is_a_backup) {
    for (const char* n : {"Original", "originals", "Original Files", "Backup", "BACKUP_2", "Vanilla (copy)", "Uninstall", "Original game files", "unmodded"})
        CHECK(is_backup_folder_name(n));
    for (const char* n : {"original-textures-dim", "Original HUD colours", "Vanilla Plus", "Backup of nothing but sounds", "golden-bright", "Restored"})
        CHECK(!is_backup_folder_name(n));
}

TEST(ingame_both_versions_are_offered_and_nothing_is_left_out_without_a_word) {
    Env env;
    const fs::path zip = env.root / "d/Six.zip";
    th::write_zip(zip, {file("Six/golden-bright/obj/o1050.objbnd.dcx", "g"), file("Six/original-textures-dim/obj/o1050.objbnd.dcx", "d"),
                        file("Six/Original/PS3_GAME/USRDIR/obj/o1050.objbnd.dcx", "v"), file("Six/readme.txt", "hi"),
                        file("Six/Original/PS3_GAME/PARAM.SFO", "s")});
    auto a = env.mgr().analyze(zip);
    CHECK_OK(a);
    CHECK_EQ(a->variants.size(), size_t(2));
    CHECK_EQ(a->left_out.size(), size_t(1));
    if (a->left_out.empty()) return;
    CHECK_EQ(a->left_out[0].folder, std::string("Six/Original"));
    CHECK_EQ(a->left_out[0].reason, std::string("backup"));
    CHECK(says(to_json(a.value()).dump(), "left_out"));
    InstallRequest rq;
    rq.archive = zip;
    rq.variant = 1;
    auto r = env.mgr().install_archive(rq);
    CHECK_OK(r);
    CHECK_EQ(th::read_file(env.mods() / path_from_utf8(r->name) / "obj/o1050.objbnd.dcx"), std::string("d"));
    CHECK_EQ(r->notes.size(), size_t(1));
    if (!r->notes.empty()) CHECK(r->notes[0].code == "left_out_backup" && r->notes[0].list == "Six/Original");

    // game files beside the only version are named too
    const fs::path other = env.root / "d/Extra.zip";
    th::write_zip(other, {file("M/PS3_GAME/USRDIR/menu/a.tpf.dcx", "a"), file("M/optional/deeper/menu/b.tpf.dcx", "b"),
                        file("M/PS3_GAME/PARAM.SFO", "s")});
    auto e = env.mgr().analyze(other);
    CHECK_OK(e);
    CHECK_EQ(e->left_out.size(), size_t(1));
    if (!e->left_out.empty()) CHECK(e->left_out[0].reason == "not_in_version" && e->left_out[0].folder == "M/optional/deeper");
}

// Bug 3: any running Soulbrandt.exe queued the change, even another copy's.
TEST(ingame_only_the_managed_copy_of_the_game_queues_a_change) {
    Env env;
    put(env.mods(), "A/menu/a.tpf.dcx");
    for (const char* dir : {"mine", "other", "shared"}) put(env.root.path(), std::string(dir) + "/Soulbrandt.exe");
    put(env.root.path(), "other/portable.txt");
    put(env.root.path(), "mine/portable.txt");
    std::vector<std::string> running;
    auto options = [&] {
        ManagerOptions o = env.options();
        o.locate.program_dir = path_to_utf8(env.root.path() / "mine");
        o.game_running = nullptr;
        o.game_processes = [&] { return running; };
        return o;
    };
    auto m = std::move(Manager::open(options()).value());
    auto exe = [&](const char* dir) { return path_to_utf8(env.root.path() / dir / "Soulbrandt.exe"); };
    auto on_disk = [&] { return th::read_file(env.mods() / "load_order.txt"); };

    running = {exe("other")};   // a portable copy elsewhere reads its own folders
    CHECK(!m->game_running());
    CHECK_OK(m->set_enabled("A", true));
    CHECK(says(on_disk(), "on A"));

    for (const std::vector<std::string>& ours : {std::vector<std::string>{exe("other"), exe("mine")}, std::vector<std::string>{""}}) {
        running = ours;   // ours among several, or one whose path cannot be read
        CHECK(m->game_running());
    }
    CHECK_OK(m->set_enabled("A", false));
    CHECK(says(on_disk(), "on A"));   // queued
    running.clear();
    CHECK_OK(m->list());              // the window reads the list when it sees the game close
    CHECK(says(on_disk(), "off A"));

    running = {exe("mine")};
    CHECK_OK(m->set_enabled("A", true));
    m.reset();
    running.clear();
    auto again = std::move(Manager::open(options()).value());   // the next start
    CHECK(says(on_disk(), "on A"));
}

// Bug 4: a mod with only menu.tpf is listed as on and changes nothing.
TEST(ingame_a_mod_with_only_the_uncompressed_form_is_told_and_fixed) {
    Menus g;
    const std::string pack = menu_pack({kMark}, 'r');
    const fs::path zip = g.env.root / "d/Only.zip";
    th::write_zip(zip, {file("menu/menu.tpf", pack)});
    Manager& m = g.open();
    InstallRequest rq;
    rq.archive = zip;
    auto r = m.install_archive(rq);
    CHECK_OK(r);
    CHECK(r->info.problem == Problem::FixIt);
    CHECK(r->info.moves.empty());
    CHECK_EQ(r->info.needs_compressed, (std::vector<std::string>{"menu/menu.tpf"}));
    CHECK_EQ(r->notes.size(), size_t(1));
    if (!r->notes.empty()) CHECK_EQ(r->notes[0].code, std::string("uncompressed_only"));
    auto c = m.check();
    CHECK_OK(c);
    bool warned = false;
    for (const CheckIssue& i : c->issues) warned = warned || (i.code == "mod.fix_it" && says(i.message, ".dcx") && says(i.message_pt, ".dcx"));
    CHECK(warned);
    CHECK_OK(m.fix(r->name));
    const fs::path mod = g.env.mods() / path_from_utf8(r->name);
    CHECK_EQ(dcx_decode(th::read_file(mod / "menu/menu.tpf.dcx")).value(), pack);
    auto views = m.list();
    CHECK_OK(views);
    CHECK(views->front().info.usable() && views->front().info.needs_compressed.empty());

    // both forms, or a plain copy of the disc's own file: nothing to say
    put(g.env.mods(), "Both/menu/menu.tpf", pack);
    g.mod("Both", pack);
    put(g.env.mods(), "Copy/menu/menu.tpf", menu_pack({}));
    put(g.env.mods(), "Copy/menu/x.tpf.dcx", "x");
    auto all = m.list();
    CHECK_OK(all);
    for (const ModView& v : all.value()) CHECK(v.info.needs_compressed.empty());
}

// Bug 5: the combined mod's old name, and its folder on disk.
TEST(ingame_the_old_merged_folder_is_renamed_and_keeps_its_place) {
    const std::string old = "Merged textures (made by the manager)";
    Env env;
    put(env.mods(), "Top/menu/a.tpf.dcx");
    put(env.mods(), old + "/menu/a.tpf.dcx", "merged");
    put(env.mods(), old + "/desmm-merged.json", "{}");
    put(env.mods(), "Low/menu/a.tpf.dcx");
    put(env.mods(), "load_order.txt", "on Top\noff " + old + "\non Low\n");
    env.running = true;
    { auto m = env.open(); }
    CHECK(fs::exists(env.mods() / path_from_utf8(old)));   // never under a running game
    env.running = false;
    auto m = env.open();
    CHECK(!fs::exists(env.mods() / path_from_utf8(old)));
    CHECK_EQ(th::read_file(env.mods() / path_from_utf8(kMergedModName) / "menu/a.tpf.dcx"), std::string("merged"));
    auto order = m->order();
    CHECK_OK(order);
    CHECK_EQ(order->file.size(), size_t(3));
    if (order->file.size() == 3) CHECK(order->file[1].name == kMergedModName && !order->file[1].on && order->file[0].name == "Top");
    CHECK(is_merged_mod_name(old));
}

TEST(ingame_a_script_only_combination_is_in_the_plan_report) {
    MergeReport r;
    r.pair.state = "combined";
    r.pair.archstones = "Better Archstones";
    r.pair.ruler = "Storm Ruler Anywhere";
    r.pair.files = {"script/m02.luabnd.dcx.sdat"};
    const std::string j = to_json(r).dump();
    CHECK(says(j, "\"pair\"") && says(j, "script/m02.luabnd.dcx.sdat"));
}

// Item 7: said, never blocked.
TEST(ingame_gray_outline_removal_says_what_was_seen_in_game) {
    Env env;
    const fs::path zip = env.root / "d/Gray outline removal-8-1-0-1568591343.zip";
    th::write_zip(zip, {file("menu/a.tpf.dcx", "a")});
    InstallRequest rq;
    rq.archive = zip;
    rq.enable = true;
    auto r = env.mgr().install_archive(rq);
    CHECK_OK(r);
    CHECK(r->enabled);
    CHECK_EQ(r->notes.size(), size_t(1));
    if (!r->notes.empty()) CHECK(says(r->notes[0].en, "No visible difference was seen on Soulbrandt 0.2.2"));
    auto c = env.mgr().check();
    CHECK_OK(c);
    bool info = false;
    for (const CheckIssue& i : c->issues) info = info || (i.code == "mod.no_visible_difference" && i.severity == "info");
    CHECK(info);
}

// The same with the game folder unknown: it must not read as fine, and Fix it must work.
TEST(ingame_menu_tpf_alone_is_told_without_knowing_the_game_folder) {
    Env env;
    put(env.mods(), "Only/menu/menu.tpf", "plain menu pack");
    ManagerOptions o = env.options();
    auto m = Manager::open(o);
    CHECK_OK(m);
    auto views = m.value()->list();
    CHECK_OK(views);
    CHECK_EQ(views->front().info.needs_compressed, (std::vector<std::string>{"menu/menu.tpf"}));
    CHECK_OK(m.value()->fix("Only"));
    CHECK(fs::exists(env.mods() / "Only/menu/menu.tpf.dcx"));
}
