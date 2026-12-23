// SPDX-License-Identifier: MIT
// What Soulbrandt 0.2.2 added for mods (docs/143 sections 2c, 4a-4g, 8), as the manager sees it: changed programs and
// patch files, native plugins, open-format sound and movies, new worlds, the me3 mod profile, merged shared files.
// Fixtures are made up on the spot; no game data.
#include "helpers.hpp"
#include "desmm/classify.hpp"
#include "desmm/conflicts.hpp"
#include "desmm/profile.hpp"
#include "desmm/sha256.hpp"

using namespace desmm;
using th::Env;
using th::file;
using th::put;

namespace {

ModInfo scan(const fs::path& folder, const GameIndex* g = nullptr) {
    ScanOptions o;
    o.game = g;
    return classify_mod(folder, o);
}

GameIndex fake_game() {
    return GameIndex::from_paths({"chr/c0000.anibnd.dcx", "map/mapstudio/m01_00_00_00.msb", "param/gameparam/gameparamna.parambnd.dcx", "menu/menu.tpf.dcx",
                                  "sound/ds_bgm_m01.mowb", "movie/ds_title.pam", "msg/na/menu.msgbnd.dcx"});
}

std::vector<std::string> names_of(const std::vector<OrderEntry>& v) {
    std::vector<std::string> n;
    for (const auto& e : v) n.push_back(e.name);
    return n;
}

}  // namespace

// ------------------------------------------------------------------------------------------------ changed programs

TEST(program_a_changed_eboot_waits_for_the_games_fix_it) {
    th::TempDir d;
    put(d.path(), "Mod/menu/a.tpf");
    put(d.path(), "Mod/EBOOT.BIN");
    ModInfo m = scan(d / "Mod");
    CHECK_EQ(m.problem, Problem::Program);
    CHECK_EQ(std::string(problem_label(m.problem)), std::string("Fix it (changes the program)"));
    CHECK_EQ(std::string(problem_code(m.problem)), std::string("program"));
    CHECK_EQ(m.program_file, std::string("EBOOT.BIN"));
    CHECK_EQ(m.kind, Kind::Gameplay);   // a changed program is gameplay (online play off)
    CHECK_EQ(m.files, size_t(1));       // the program is not one of the game's files
    CHECK(m.has_feature("program"));
    CHECK(!m.moves.size());             // the manager never "fixes" it: the game does
    CHECK(std::string(problem_advice(m.problem)).find("Mods window") != std::string::npos);
}

TEST(program_xdelta_and_bsdiff_count_at_the_top_or_one_folder_down) {
    for (const char* rel : {"Mod/fix.xdelta", "Mod/fix.XDELTA3", "Mod/fix.vcdiff", "Mod/fix.bsdiff", "Mod/fix.bsdiff4", "Mod/fix.bsdiff40", "Mod/fix.bsdiff43",
                            "Mod/Extra/fix.xdelta", "Mod/EBOOT.ELF", "Mod/eboot.self"}) {
        th::TempDir d;
        put(d.path(), "Mod/menu/a.tpf");
        put(d.path(), rel);
        ModInfo m = scan(d / "Mod");
        CHECK_EQ(m.problem, Problem::Program);
        CHECK(!m.program_file.empty());
    }
    th::TempDir d;   // two folders down, or inside one of the game's folders, setup does not look
    put(d.path(), "Mod/menu/a.tpf");
    put(d.path(), "Mod/Extra/Deeper/fix.xdelta");
    put(d.path(), "Mod/menu/EBOOT.BIN");
    ModInfo m = scan(d / "Mod");
    CHECK(m.usable());
    CHECK(m.program_file.empty());
}

TEST(program_after_the_games_fix_it_the_derived_patch_file_makes_it_usable) {
    th::TempDir d;
    put(d.path(), "Mod/menu/a.tpf");
    put(d.path(), "Mod/EBOOT.BIN");
    put(d.path(), "Mod/soulbrandt_eboot_patch.yml", "PPU-hash: ...");
    ModInfo m = scan(d / "Mod");
    CHECK(m.usable());
    CHECK(m.program_patched);
    CHECK_EQ(m.kind, Kind::Gameplay);
    CHECK(!m.online_ok());
    CHECK(m.has_feature("program"));
    CHECK(m.has_feature("patches"));
    CHECK_EQ(m.files, size_t(1));   // neither the program nor the patch file is one of the game's files
    CHECK_EQ(m.patch_files, (std::vector<std::string>{"soulbrandt_eboot_patch.yml"}));
}

TEST(program_when_the_game_could_not_use_it_the_reason_is_shown) {
    th::TempDir d;
    put(d.path(), "Mod/menu/a.tpf");
    put(d.path(), "Mod/fix.xdelta");
    put(d.path(), "Mod/soulbrandt_eboot_problem.txt", "The difference was made from\r\nanother version of the game.\r\n");
    ModInfo m = scan(d / "Mod");
    CHECK_EQ(m.problem, Problem::ProgramFailed);
    CHECK_EQ(std::string(problem_label(m.problem)), std::string("Changed program file"));
    CHECK_EQ(std::string(problem_code(m.problem)), std::string("program_failed"));
    CHECK(m.program_problem.find("another version of the game") != std::string::npos);
    CHECK(m.program_problem.find('\n') == std::string::npos);
    CHECK(m.reason.find("another version") != std::string::npos);
    CHECK(!m.usable());
    // if the patch file is there too (Fix it worked afterwards), the patch file wins: the game's own file is the newer truth (inferred)
    put(d.path(), "Mod/soulbrandt_eboot_patch.yml", "x");
    CHECK(scan(d / "Mod").usable());
}

TEST(program_only_mods_are_valid_not_no_game_files) {
    {   // only a changed program
        th::TempDir d;
        put(d.path(), "Mod/EBOOT.BIN");
        put(d.path(), "Mod/README.txt", "notes");
        ModInfo m = scan(d / "Mod");
        CHECK_EQ(m.problem, Problem::Program);
        CHECK_EQ(m.files, size_t(0));
    }
    {   // only an RPCS3 patch file ("A mod can be only a patch file")
        th::TempDir d;
        put(d.path(), "Mod/BLUS30443_patch.yml", "Version: 1.2");
        ModInfo m = scan(d / "Mod");
        CHECK(m.usable());
        CHECK_EQ(m.kind, Kind::Gameplay);   // a patch can change anything
        CHECK(m.has_feature("patches"));
        CHECK_EQ(m.files, size_t(0));
    }
    {   // patch.yml beside the game's folders, not counted as a game file
        th::TempDir d;
        put(d.path(), "Mod/PS3_GAME/USRDIR/menu/a.tpf");
        put(d.path(), "Mod/PS3_GAME/USRDIR/patch.yml");
        ModInfo m = scan(d / "Mod");
        CHECK(m.usable());
        CHECK_EQ(m.files, size_t(1));
        CHECK_EQ(m.kind, Kind::Gameplay);
        CHECK(m.has_feature("patches"));
    }
    {   // a patch file beside loose game files does not stop Fix it
        th::TempDir d;
        put(d.path(), "Mod/c0000.anibnd.dcx", "loose");
        put(d.path(), "Mod/patch.yml");
        put(d.path(), "Mod/EBOOT.BIN");
        const GameIndex g = fake_game();
        ModInfo m = scan(d / "Mod", &g);
        CHECK_EQ(m.problem, Problem::FixIt);
        CHECK_EQ(m.moves.size(), size_t(1));
    }
}

TEST(program_an_eboot_where_setup_does_not_look_is_flagged_not_used) {
    th::TempDir d;
    put(d.path(), "Mod/PS3_GAME/USRDIR/menu/a.tpf");
    put(d.path(), "Mod/PS3_GAME/USRDIR/EBOOT.BIN");   // two folders down: setup reads the top and one folder down only (4g)
    ModInfo m = scan(d / "Mod");
    CHECK(m.usable());
    CHECK(m.has_feature("program_unread"));
    CHECK(m.program_file.empty());
}

TEST(program_an_update_drops_the_derived_files_and_asks_for_fix_it_again) {
    Env env;
    const fs::path z1 = env.root / "downloads/v1.zip";
    th::write_zip(z1, {file("menu/m.tpf", "v1"), file("EBOOT.BIN", "prog1")});
    InstallRequest rq1;
    rq1.archive = z1;
    rq1.name = "Mod";
    auto r1 = env.mgr().install_archive(rq1);
    CHECK_OK(r1);
    CHECK_EQ(r1->info.problem, Problem::Program);
    // the game's Fix it writes its derived file into the mod's folder
    th::write_file(env.mods() / "Mod/soulbrandt_eboot_patch.yml", "rows");
    CHECK(env.mgr().list()->front().info.usable());

    const fs::path z2 = env.root / "downloads/v2.zip";
    th::write_zip(z2, {file("menu/m.tpf", "v2"), file("EBOOT.BIN", "prog2")});
    InstallRequest rq2;
    rq2.archive = z2;
    rq2.name = "Mod";
    rq2.replace = true;
    auto r2 = env.mgr().install_archive(rq2);
    CHECK_OK(r2);
    CHECK(!fs::exists(env.mods() / "Mod/soulbrandt_eboot_patch.yml"));   // it named the old file's checksum: the game must read the new one
    CHECK_EQ(r2->info.problem, Problem::Program);
    // a rollback brings back the old folder, derived file included (the patch matches the old program)
    auto points = env.mgr().restore_points();
    CHECK_OK(points);
    bool restored = false;
    for (const auto& p : points.value()) {
        if (p.reason != "update") continue;
        CHECK_OK(env.mgr().apply_restore_point(p.id));
        restored = true;
        break;
    }
    CHECK(restored);
    CHECK(fs::exists(env.mods() / "Mod/soulbrandt_eboot_patch.yml"));
}

// ---------------------------------------------------------------------------------------------------------- plugins

TEST(plugins_a_dll_outside_the_games_folders_is_a_native_plugin) {
    th::TempDir d;
    put(d.path(), "Mod/plugins/counter.dll", "MZ");
    ModInfo m = scan(d / "Mod");
    CHECK(m.usable());                       // a plugin-only mod
    CHECK_EQ(m.plugins, (std::vector<std::string>{"plugins/counter.dll"}));
    CHECK(m.has_feature("plugin"));
    CHECK_EQ(m.kind, Kind::Gameplay);        // online play is off while a plugin is loaded
    th::TempDir d2;                          // next to game files
    put(d2.path(), "Mod/menu/a.tpf");
    put(d2.path(), "Mod/plugins/counter.dll");
    ModInfo m2 = scan(d2 / "Mod");
    CHECK(m2.usable());
    CHECK_EQ(m2.files, size_t(1));
    CHECK(m2.has_feature("plugin"));
    th::TempDir d3;                          // a dll inside one of the game's folders is just a file there
    put(d3.path(), "Mod/movie/avcodec-62.dll");
    ModInfo m3 = scan(d3 / "Mod");
    CHECK(m3.plugins.empty());
    CHECK_EQ(m3.kind, Kind::Look);
}

// ----------------------------------------------------------------------------------------------- new kinds of content

TEST(content_open_sound_and_movies_are_valid_and_look_only) {
    th::TempDir d;
    put(d.path(), "Mod/sound/ds_bgm_m01/1.wav");
    put(d.path(), "Mod/sound/ds_bgm_m01/1.loop", "none");
    put(d.path(), "Mod/sound/ds_bgm_m01/v111400100.ogg");
    put(d.path(), "Mod/movie/ds_title.webm");
    const GameIndex g = fake_game();
    ModInfo m = scan(d / "Mod", &g);
    CHECK(m.usable());
    CHECK_EQ(m.kind, Kind::Look);            // online play stays on
    CHECK_EQ(m.files, size_t(4));
    CHECK_EQ(m.unused_files, size_t(0));
    CHECK(m.has_feature("open_audio"));
    CHECK(m.has_feature("open_movie"));
}

TEST(content_new_worlds_and_areas_toml_are_valid) {
    th::TempDir d;
    put(d.path(), "Mod/map/m09_00_00_00/m09_00_00_00.flver");
    put(d.path(), "Mod/map/mapstudio/m09_00_00_00.msb");
    put(d.path(), "Mod/soulbrandt/areas.toml", "[[area]]\nworld = 9\n");
    const GameIndex g = fake_game();
    ModInfo m = scan(d / "Mod", &g);
    CHECK(m.usable());
    CHECK_EQ(m.unused_files, size_t(0));     // soulbrandt/areas.toml is read by the game
    CHECK_EQ(m.files, size_t(3));
    CHECK_EQ(m.kind, Kind::Gameplay);
    CHECK(m.has_feature("new_world"));
    th::TempDir d2;                          // another file in that folder is not read
    put(d2.path(), "Mod/map/m09_00_00_00/m09_00_00_00.flver");
    put(d2.path(), "Mod/soulbrandt/notes.dat");
    ModInfo m2 = scan(d2 / "Mod", &g);
    CHECK_EQ(m2.unused_files, size_t(1));
    th::TempDir d3;                          // the disc's own worlds are not "new"
    put(d3.path(), "Mod/map/m01_00_00_00/m01_00_00_00.flver");
    CHECK(!scan(d3 / "Mod", &g).has_feature("new_world"));
}

TEST(content_bigger_textures_are_plain_look_only_files) {
    th::TempDir d;
    put(d.path(), "Mod/chr/c1000.tpf.dcx", "a very big texture");
    put(d.path(), "Mod/parts/bd_m_1000.partsbnd.dcx");
    ModInfo m = scan(d / "Mod");
    CHECK(m.usable());
    CHECK_EQ(m.kind, Kind::Look);
}

TEST(content_files_the_game_never_opens_do_not_make_a_mod_gameplay) {
    th::TempDir d;
    put(d.path(), "Mod/facegen/facegen.fgbnd");
    put(d.path(), "Mod/backup/param/gameparam/gameparamna.parambnd.dcx");   // a copy kept to undo the mod
    const GameIndex g = fake_game();
    ModInfo m = scan(d / "Mod", &g);
    CHECK(m.usable());
    CHECK_EQ(m.kind, Kind::Look);
    CHECK_EQ(m.unused_files, size_t(1));
}

// ---------------------------------------------------------------------------------------------------- merged files

TEST(conflicts_param_and_text_files_are_combined_by_the_game) {
    Env env;
    put(env.mods(), "A/param/gameparam/gameparamna.parambnd.dcx", "a");
    put(env.mods(), "B/param/gameparam/gameparamna.parambnd.dcx", "b");
    put(env.mods(), "A/msg/na_english/item.msgbnd.dcx", "a");
    put(env.mods(), "B/msg/na_english/item.msgbnd.dcx", "b");
    put(env.mods(), "A/chr/c0000.anibnd.dcx", "a");
    put(env.mods(), "B/chr/c0000.anibnd.dcx", "b");
    auto& m = env.mgr();
    CHECK_OK(m.set_order({{"A", true}, {"B", true}}));
    auto c = m.conflicts();
    CHECK_OK(c);
    size_t merged = 0, plain = 0;
    for (const auto& f : c->files) (f.merged ? merged : plain)++;
    CHECK_EQ(merged, size_t(2));
    CHECK_EQ(plain, size_t(1));
    auto b = c->find("B");
    CHECK_EQ(b->loses.size(), size_t(1));          // only the animation file is really lost
    CHECK_EQ(b->loses[0].path, std::string("chr/c0000.anibnd.dcx"));
    CHECK_EQ(b->merged, size_t(2));
    CHECK_EQ(c->find("A")->wins.size(), size_t(1));
}

// ------------------------------------------------------------------------------------------------------ the profile

namespace {
const char* kGood = "profileVersion = \"v1\"\n[[supports]]\ngame = \"demonssouls\"\n";
Profile read_in(Env& env, const std::string& text) {
    th::write_file(env.mods() / "soulbrandt.me3", text);
    return read_profile(env.mods() / "soulbrandt.me3", env.mods(), env.root / "plugins_allowed.txt");
}
}  // namespace

TEST(profile_reads_packages_in_me3_order_and_lists_them_the_other_way_round) {
    Env env;
    put(env.mods(), "Armour/menu/a.tpf");
    put(env.mods(), "Textures/menu/t.tpf");
    put(env.mods(), "Old Fonts/font/f.bin");
    put(env.mods(), "Unlisted/menu/u.tpf");
    const Profile p = read_in(env, std::string(kGood) +
                                       "[[packages]]\nid = \"armour\"\npath = 'Armour'   # relative to the profile's folder\n"
                                       "[[packages]]\nid = \"textures\"\npath = \"Textures\"\nload_after = [{ id = \"armour\", optional = true }]\n"
                                       "[[packages]]\npath = 'Old Fonts'\nenabled = false\n");
    CHECK(p.present);
    CHECK(p.usable);
    CHECK_EQ(p.packages.size(), size_t(3));
    CHECK_EQ(p.packages[0].name, std::string("Armour"));   // me3's order: the later one wins files
    CHECK_EQ(p.packages[2].name, std::string("Old Fonts"));
    CHECK(!p.packages[2].enabled);
    CHECK(p.packages[0].in_mods_dir);
    const auto w = p.window_order({"Armour", "Old Fonts", "Textures", "Unlisted"});
    CHECK_EQ(names_of(w), (std::vector<std::string>{"Old Fonts", "Textures", "Armour", "Unlisted"}));   // reversed, then the rest off
    CHECK(!w[0].on);
    CHECK(w[1].on);
    CHECK(!w[3].on);
}

TEST(profile_load_after_and_load_before_move_packages) {
    Env env;
    for (const char* n : {"A", "B", "C"}) put(env.mods(), std::string(n) + "/menu/x.tpf");
    const Profile p = read_in(env, std::string(kGood) +
                                       "[[packages]]\nid = \"a\"\npath = 'A'\nload_after = [{ id = \"c\" }]\n"
                                       "[[packages]]\nid = \"b\"\npath = 'B'\n"
                                       "[[packages]]\nid = \"c\"\npath = 'C'\nload_before = [{ id = \"b\" }]\n");
    CHECK(p.usable);
    // c must load before b, and a after c; where nothing is said the file's order holds: c, a, b
    CHECK_EQ(p.packages.size(), size_t(3));
    auto index = [&](const char* n) { for (size_t i = 0; i < p.packages.size(); ++i) if (p.packages[i].name == n) return int(i); return -1; };
    CHECK(index("C") < index("A"));
    CHECK(index("C") < index("B"));
}

TEST(profile_aliases_packages_missing_folders_and_unknown_keys) {
    Env env;
    put(env.mods(), "Armour/menu/a.tpf");
    const Profile p = read_in(env, "profileVersion = \"v1\"\nsavefile = \"x.sl2\"\nmem_patch = true\n"
                                   "[[package]]\nsource = 'Armour'\n[[package]]\nid = \"gone\"\npath = 'Nowhere'\n"
                                   "[[native]]\npath = 'plugins/p.dll'\n");
    CHECK(p.usable);                               // no [[supports]] at all is fine
    CHECK_EQ(p.packages.size(), size_t(1));
    CHECK_EQ(p.missing, (std::vector<std::string>{"gone"}));
    CHECK_EQ(p.ignored_keys, (std::vector<std::string>{"savefile", "mem_patch"}));
    CHECK_EQ(p.natives.size(), size_t(1));
    CHECK(p.natives[0].status == PluginStatus::NotThere);
}

TEST(profile_a_package_outside_the_mods_folder_is_named_by_its_id) {
    Env env;
    put(env.root.path(), "elsewhere/Cool Mod/menu/a.tpf");
    const std::string path = path_to_utf8(env.root / "elsewhere/Cool Mod");
    const Profile p = read_in(env, std::string(kGood) + "[[packages]]\nid = \"cool\"\npath = '" + path + "'\n[[packages]]\npath = '" + path + "'\n");
    CHECK(p.usable);
    CHECK_EQ(p.packages.size(), size_t(2));
    CHECK(!p.packages[0].in_mods_dir);
    CHECK_EQ(p.packages[0].name, std::string("cool"));
    CHECK_EQ(p.packages[1].name, std::string("Cool Mod"));
}

TEST(profile_cases_the_game_cannot_use) {
    Env env;
    put(env.mods(), "A/menu/a.tpf");
    put(env.mods(), "B/menu/b.tpf");
    struct Case { const char* text; const char* code; };
    const Case cases[] = {
        {"profileVersion = \"v2\"\n", "version"},
        {"[[packages]]\npath = 'A'\n", "version"},
        {"profileVersion = \"v1\"\n[[supports]]\ngame = \"eldenring\"\n", "other_game"},
        {"profileVersion = \"v1\"\n[[packages]]\nid = \"x\"\n", "no_path"},
        {"profileVersion = \"v1\"\n[[packages]]\npath = 'A'\nload_after = [{ id = \"zzz\" }]\n", "dependency"},
        {"profileVersion = \"v1\"\n[[packages]]\npath = 'A'\nload_before = [{ id = \"zzz\" }]\n", "dependency"},
        {"profileVersion = \"v1\"\n[[packages]]\nid = \"a\"\npath = 'A'\nload_after = [{ id = \"b\" }]\n[[packages]]\nid = \"b\"\npath = 'B'\nload_after = [{ id = \"a\" }]\n", "circle"},
        {"profileVersion = \"v1\"\nprofileVersion = \"v1\"\n", "not_toml"},
        {"profileVersion = \"v1\"\npath = \"bad \\q escape\"\n", "not_toml"},
        {"profileVersion = \"v1\"\n[[packages]]\npath = 'A\n", "not_toml"},
        {"profileVersion = 'v1'\nx = 1.5\n", "not_toml"},
        {"profileVersion = \"v1\"\nx = \"\"\"multi\nline\"\"\"\n", "not_toml"},
    };
    for (const Case& c : cases) {
        const Profile p = read_in(env, c.text);
        CHECK(p.present);
        CHECK(!p.usable);
        CHECK_EQ(p.why_code, std::string(c.code));
        CHECK(!p.why_not.empty());
        CHECK(p.packages.empty());
    }
    const Profile bad_utf8 = read_in(env, std::string("profileVersion = \"v1\"\n# \xff\xfe\n"));
    CHECK_EQ(bad_utf8.why_code, std::string("not_utf8"));
    // an optional dependency that is not there is fine; a package whose folder is missing is dropped before ordering
    const Profile ok = read_in(env, std::string(kGood) + "[[packages]]\npath = 'A'\nload_after = [{ id = \"zzz\", optional = true }]\n");
    CHECK(ok.usable);
    const Profile dropped = read_in(env, std::string(kGood) + "[[packages]]\nid = \"gone\"\npath = 'Nowhere'\n[[packages]]\npath = 'A'\nload_after = [{ id = \"gone\", optional = true }]\n");
    CHECK(dropped.usable);
    const Profile hard = read_in(env, std::string(kGood) + "[[packages]]\nid = \"gone\"\npath = 'Nowhere'\n[[packages]]\npath = 'A'\nload_after = [{ id = \"gone\" }]\n");
    CHECK_EQ(hard.why_code, std::string("dependency"));
}

TEST(profile_reads_comments_dotted_keys_bom_and_multiline_arrays) {
    Env env;
    put(env.mods(), "A/menu/a.tpf");
    const Profile p = read_in(env, "\xEF\xBB\xBF# a comment\nprofileVersion = \"v1\"   # trailing\n\"quoted key\" = 1\na.b.c = true\n"
                                   "[[supports]]\ngame = 'demonssouls'\n[[packages]]\nid = \"u\\u00e9\"\npath = 'A'\nload_after = [\n  { id = \"x\", optional = true },  # c\n]\n");
    CHECK(p.usable);
    CHECK_EQ(p.packages.size(), size_t(1));
    CHECK_EQ(p.packages[0].id, std::string("u\xC3\xA9"));
    CHECK_EQ(p.ignored_keys, (std::vector<std::string>{"quoted key", "a"}));
}

TEST(profile_natives_status_comes_from_the_players_allow_list_and_is_never_written) {
    Env env;
    put(env.mods(), "plugins/ok.dll", "ok plugin");
    put(env.mods(), "plugins/new.dll", "new plugin");
    put(env.mods(), "plugins/changed.dll", "now different");
    const std::string sum_ok = sha256_hex("ok plugin");
    const std::string allow = "# the player's own file\n" + sum_ok + " ok.dll\n" + sha256_hex("before") + " changed.dll\n";
    th::write_file(env.root / "plugins_allowed.txt", allow);
    const Profile p = read_in(env, std::string(kGood) + "[[natives]]\npath = 'plugins/ok.dll'\n[[natives]]\npath = 'plugins/new.dll'\n[[natives]]\npath = 'plugins/changed.dll'\n[[natives]]\npath = 'plugins/gone.dll'\n");
    CHECK(p.usable);
    CHECK_EQ(p.natives.size(), size_t(4));
    CHECK(p.natives[0].status == PluginStatus::Allowed);
    CHECK(p.natives[1].status == PluginStatus::NotAllowed);
    CHECK(p.natives[2].status == PluginStatus::Changed);
    CHECK(p.natives[3].status == PluginStatus::NotThere);
    CHECK_EQ(std::string(plugin_status_code(p.natives[2].status)), std::string("changed"));
    CHECK_EQ(th::read_file(env.root / "plugins_allowed.txt"), allow);   // read only

    // and through the manager: no call ever writes it, or the profile
    auto& m = env.mgr();
    const std::string profile_before = th::read_file(env.mods() / "soulbrandt.me3");
    (void)m.list();
    (void)m.check();
    (void)m.set_order({});
    CHECK_EQ(th::read_file(env.root / "plugins_allowed.txt"), allow);
    CHECK_EQ(th::read_file(env.mods() / "soulbrandt.me3"), profile_before);
}

// -------------------------------------------------------------------------------------- the manager with a profile

TEST(manager_with_a_profile_shows_it_and_refuses_changes_that_would_do_nothing) {
    Env env;
    put(env.mods(), "Armour/menu/a.tpf");
    put(env.mods(), "Textures/menu/t.tpf");
    put(env.mods(), "Unlisted/menu/u.tpf");
    auto& m = env.mgr();
    CHECK_OK(m.set_order({{"Unlisted", true}, {"Armour", false}}));   // before the profile: load_order.txt works
    const std::string order_before = th::read_file(env.mods() / "load_order.txt");
    th::write_file(env.mods() / "soulbrandt.me3", std::string(kGood) + "[[packages]]\npath = 'Armour'\n[[packages]]\npath = 'Textures'\nenabled = false\n");

    auto list = m.list();
    CHECK_OK(list);
    CHECK_EQ(list->size(), size_t(3));
    CHECK_EQ(list.value()[0].info.name, std::string("Textures"));   // the one that gives files first
    CHECK(!list.value()[0].info.enabled);
    CHECK_EQ(list.value()[1].info.name, std::string("Armour"));
    CHECK(list.value()[1].info.enabled);                            // load_order.txt said off: the profile decides
    CHECK(list.value()[1].from_profile);
    CHECK_EQ(list.value()[2].info.name, std::string("Unlisted"));
    CHECK(!list.value()[2].info.enabled);                           // load_order.txt said on: not read
    auto ov = m.order();
    CHECK_OK(ov);
    CHECK(ov->profile.usable);
    CHECK(ov->profile_effective.has_value());

    CHECK_ERR(m.set_enabled("Armour", false), ErrorCode::ProfileActive);
    CHECK_ERR(m.move("Armour", {MoveSpec::Kind::Top, 0}), ErrorCode::ProfileActive);
    CHECK_ERR(m.set_order({{"Armour", true}}), ErrorCode::ProfileActive);
    CHECK_EQ(th::read_file(env.mods() / "load_order.txt"), order_before);   // nothing was pretended

    auto rep = m.check();
    CHECK_OK(rep);
    bool said = false;
    for (const auto& i : rep->issues) said = said || i.code == "profile.active";
    CHECK(said);

    // an unusable profile is not obeyed: load_order.txt works again, and check() says why
    th::write_file(env.mods() / "soulbrandt.me3", "profileVersion = \"v9\"\n");
    CHECK_OK(m.set_enabled("Armour", true));
    auto rep2 = m.check();
    bool warned = false;
    for (const auto& i : rep2->issues) warned = warned || i.code == "profile.unused";
    CHECK(warned);
}

TEST(manager_installing_with_a_profile_keeps_the_order_file_and_does_not_claim_the_mod_is_on) {
    Env env;
    th::write_file(env.mods() / "soulbrandt.me3", kGood);
    const fs::path z = env.root / "downloads/m.zip";
    th::write_zip(z, {file("menu/m.tpf", "x")});
    InstallRequest rq;
    rq.archive = z;
    rq.name = "Fresh";
    rq.enable = true;
    auto r = env.mgr().install_archive(rq);
    CHECK_OK(r);
    CHECK(r->profile_active);
    CHECK(!r->enabled);                                         // the profile does not list it
    CHECK(fs::exists(env.mods() / "load_order.txt"));           // kept in step for the day the profile goes away
    CHECK(th::read_file(env.mods() / "load_order.txt").find("on Fresh") != std::string::npos);
    CHECK(!env.mgr().list()->front().info.enabled);
}

TEST(install_an_archive_of_only_a_patch_file_is_a_mod_not_loose_files) {
    Env env;
    const fs::path z = env.root / "downloads/p.zip";
    th::write_zip(z, {file("Wrapper/BLUS30443_patch.yml", "Version: 1.2"), file("Wrapper/README.txt", "notes")});
    auto an = env.mgr().analyze(z);
    CHECK_OK(an);
    CHECK(!an->loose);
    CHECK_EQ(an->variants.size(), size_t(1));
    CHECK_EQ(an->variants[0].files, size_t(0));
    CHECK(an->variants[0].kind == Kind::Gameplay);
    InstallRequest rq;
    rq.archive = z;
    auto r = env.mgr().install_archive(rq);
    CHECK_OK(r);
    CHECK(r->info.usable());
    CHECK(r->info.has_feature("patches"));

    const fs::path z2 = env.root / "downloads/e.zip";   // an EBOOT with the game's folders: gameplay, and the game's Fix it is asked for
    th::write_zip(z2, {file("menu/a.tpf", "a"), file("EBOOT.BIN", "prog")});
    auto an2 = env.mgr().analyze(z2);
    CHECK_OK(an2);
    CHECK_EQ(an2->variants[0].files, size_t(1));
    CHECK(an2->variants[0].kind == Kind::Gameplay);
}

// A profile nested thousands deep must end in a plain refusal, never in a stack overflow (arrays, inline tables, dotted keys).
TEST(profile_nested_too_deeply_is_refused_not_a_crash) {
    Env env;
    std::string tables, dotted = "a";
    for (int i = 0; i < 100000; ++i) tables += "{a=", dotted += ".a";
    const std::string texts[] = {"x = " + std::string(100000, '['), "x = " + tables, dotted + " = 1\n", "[" + dotted + "]\n"};
    for (const std::string& t : texts) {
        put(env.mods(), "soulbrandt.me3", "profileVersion = \"v1\"\n" + t);
        const Profile p = read_profile(env.mods() / "soulbrandt.me3", env.mods());
        CHECK(!p.usable);
    }
}
