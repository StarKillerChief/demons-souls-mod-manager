// SPDX-License-Identifier: MIT
// The classifier: content roots, online (look only) or offline (gameplay), and every "needs attention" case.
#include <cstdlib>
#include "helpers.hpp"
#include "desmm/classify.hpp"
#include "desmm/roots.hpp"

using namespace desmm;
using th::put;

namespace {

ModInfo scan(const fs::path& folder, const GameIndex* g = nullptr, size_t max = 200000) {
    ScanOptions o;
    o.game = g;
    o.max_files = max;
    return classify_mod(folder, o);
}

// A pretend disc: a few of the game's own files, as relative paths below USRDIR.
GameIndex fake_game() {
    return GameIndex::from_paths({
        "chr/c0000.anibnd.dcx",
        "chr/c1000.anibnd.dcx",
        "map/mapstudio/m01_00_00_00.msb",
        "map/m01_00_00_00/m01_00_00_00.flver",
        "param/gameparam/gameparamna.parambnd.dcx",
        "param/drawparam/dp_m01.parambnd.dcx",
        "menu/menu.tpf.dcx",
        "font/fonts.fontbnd.dcx",
        "msg/na/menu.msgbnd.dcx",
        "msg/eu/menu.msgbnd.dcx",
        "facegen/facegen.fgbnd",
    });
}

}  // namespace

// ---------------------------------------------------------------------------------------------- online or offline

TEST(kind_look_only_folders) {
    for (const char* top : {"facegen", "font", "item", "menu", "movie", "msg", "mtd", "parts", "remo", "sfx", "shader", "sound"}) {
        th::TempDir d;
        put(d.path(), std::string("Mod/") + top + "/thing.bin");
        ModInfo m = scan(d / "Mod");
        CHECK(m.usable());
        CHECK_EQ(m.kind, Kind::Look);
        CHECK_EQ(m.files, size_t(1));
    }
}

TEST(kind_gameplay_for_everything_else) {
    for (const char* rel : {"param/gameparam/gameparamna.parambnd.dcx", "chr/c0000.anibnd.dcx", "obj/o0100.objbnd.dcx", "script/x.luabnd.dcx",
                            "map/mapstudio/m01_00_00_00.msb", "map/m01_00_00_00/h01.hkx", "map/m01_00_00_00/n01.nvm", "other/x.bin",
                            "paramdef/x.paramdef", "testdata/x.bin", "tropdir/x.bin"}) {
        th::TempDir d;
        put(d.path(), std::string("Mod/") + rel);
        ModInfo m = scan(d / "Mod");
        CHECK(m.usable());
        CHECK_EQ(m.kind, Kind::Gameplay);
    }
}

TEST(kind_textures_anywhere_and_drawparam_and_flver_are_look_only) {
    for (const char* rel : {"chr/c0000.tpf", "chr/c0000.tpf.dcx", "obj/o.dds", "map/m01/tex.png", "param/drawparam/dp_m01.parambnd.dcx",
                            "map/m01_00_00_00/m01_00_00_00.flver", "map/m01_00_00_00/m01_00_00_00.flver.dcx"}) {
        th::TempDir d;
        put(d.path(), std::string("Mod/") + rel);
        ModInfo m = scan(d / "Mod");
        CHECK(m.usable());
        CHECK_EQ(m.kind, Kind::Look);
    }
}

TEST(kind_one_gameplay_file_makes_the_mod_gameplay) {
    th::TempDir d;
    put(d.path(), "Mod/menu/a.tpf");
    put(d.path(), "Mod/param/gameparam/p.parambnd");
    ModInfo m = scan(d / "Mod");
    CHECK_EQ(m.kind, Kind::Gameplay);
    CHECK_EQ(m.gameplay_samples, std::vector<std::string>{"param/gameparam/p.parambnd"});
    CHECK(!m.online_ok());
}

TEST(kind_any_non_note_file_beside_the_game_folders_is_gameplay) {
    for (const char* rel : {"mod.toml", "tweak.ini", "thing.dll"}) {
        th::TempDir d;
        put(d.path(), "Mod/menu/a.tpf");
        put(d.path(), std::string("Mod/") + rel);
        ModInfo m = scan(d / "Mod");
        CHECK_EQ(m.kind, Kind::Gameplay);
    }
}

TEST(kind_a_json_or_picture_at_the_top_is_the_mods_description_not_a_game_file) {
    th::TempDir d;
    put(d.path(), "Mod/menu/a.tpf");
    put(d.path(), "Mod/ptbr.json", "{}");
    put(d.path(), "Mod/preview.png");
    ModInfo m = scan(d / "Mod");
    CHECK(m.usable());
    CHECK_EQ(m.kind, Kind::Look);           // online play stays on
    CHECK_EQ(m.files, size_t(1));
    // inside the game's folders a .json is still a file the game could open
    th::TempDir d2;
    put(d2.path(), "Mod/menu/a.tpf");
    put(d2.path(), "Mod/param/gameparam/x.json", "{}");
    CHECK_EQ(scan(d2 / "Mod").kind, Kind::Gameplay);
    // a mod with nothing else is still empty
    th::TempDir d3;
    put(d3.path(), "Mod/ptbr.json", "{}");
    CHECK(!scan(d3 / "Mod").usable());
}

TEST(kind_note_files_are_not_the_mods_files) {
    th::TempDir d;
    put(d.path(), "Mod/menu/a.tpf");
    for (const char* n : {"a.txt", "b.MD", "c.pdf", "d.rtf", "e.nfo", "f.html", "g.htm", "h.url", "i.jpg", "j.jpeg", "k.gif", "l.webp", "m.bmp", "n.doc", "o.docx"}) {
        put(d.path(), std::string("Mod/") + n);                  // beside the game's folders
        put(d.path(), std::string("Mod/menu/inner_") + n);       // and inside them
    }
    put(d.path(), "Mod/Thumbs.db");
    put(d.path(), "Mod/desktop.ini");
    put(d.path(), "Mod/menu/.DS_Store");
    put(d.path(), "Mod/__MACOSX/menu/._a.tpf");
    ModInfo m = scan(d / "Mod");
    CHECK(m.usable());
    CHECK_EQ(m.kind, Kind::Look);   // none of those made it a gameplay mod
    CHECK_EQ(m.files, size_t(1));
}

// ------------------------------------------------------------------------------------------------ content roots

TEST(root_usrdir_and_ps3_game_wrappers) {
    for (const char* wrap : {"", "USRDIR/", "PS3_GAME/USRDIR/", "My Mod/", "My Mod/My Mod v1.2/", "My Mod/PS3_GAME/USRDIR/", "A/B/C/D/USRDIR/"}) {
        th::TempDir d;
        put(d.path(), std::string("Mod/") + wrap + "menu/a.tpf");
        ModInfo m = scan(d / "Mod");
        CHECK(m.usable());
        CHECK_EQ(m.files, size_t(1));
    }
    th::TempDir d;
    put(d.path(), "Mod/PS3_GAME/USRDIR/menu/a.tpf");
    CHECK_EQ(scan(d / "Mod").root_rel, std::string("PS3_GAME/USRDIR"));
}

TEST(root_two_versions_at_the_same_depth) {
    th::TempDir d;
    put(d.path(), "Mod/Option A/menu/a.tpf");
    put(d.path(), "Mod/Option B/menu/b.tpf");
    ModInfo m = scan(d / "Mod");
    CHECK_EQ(m.problem, Problem::TwoVersions);
    CHECK_EQ(m.variants.size(), size_t(2));
    CHECK(!m.usable());
    CHECK(m.reason.find("Option A") != std::string::npos);
    CHECK(m.reason.find("Option B") != std::string::npos);
}

TEST(root_two_usrdirs_are_two_versions_too) {
    th::TempDir d;
    put(d.path(), "Mod/v1/USRDIR/menu/a.tpf");
    put(d.path(), "Mod/v2/USRDIR/menu/b.tpf");
    CHECK_EQ(scan(d / "Mod").problem, Problem::TwoVersions);
}

TEST(root_shallower_candidate_wins_over_deeper_one) {
    th::TempDir d;
    put(d.path(), "Mod/menu/a.tpf");
    put(d.path(), "Mod/Extra/menu/b.tpf");
    ModInfo m = scan(d / "Mod");
    CHECK(m.usable());
    CHECK_EQ(m.root_rel, std::string(""));
    CHECK_EQ(m.files, size_t(1));
}

TEST(root_backup_folders_are_passed_over) {
    for (const char* b : {"Original", "original files", "Backup", "backup_vanilla", "Vanilla", "Uninstall", "Unmodded"}) {
        th::TempDir d;
        put(d.path(), "Mod/Real/menu/a.tpf");
        put(d.path(), std::string("Mod/") + b + "/PS3_GAME/USRDIR/menu/a.tpf");
        ModInfo m = scan(d / "Mod");
        CHECK(m.usable());   // not "two versions": the game's own copy is not a candidate
        CHECK_EQ(m.root_rel, std::string("Real"));
    }
}

TEST(root_more_than_five_folders_deep_is_not_found) {
    th::TempDir d;
    put(d.path(), "Mod/a/b/c/d/e/f/menu/a.tpf");
    ModInfo m = scan(d / "Mod");
    CHECK_EQ(m.problem, Problem::NoGameFiles);
}

TEST(root_search_is_pure_over_a_path_list) {
    auto r = find_content_roots(subdirs_from_paths({"Mod/PS3_GAME/USRDIR/menu/a.tpf", "Mod/readme.txt"}));
    CHECK_EQ(r.candidates, std::vector<std::string>{"Mod/PS3_GAME/USRDIR"});
    auto two = find_content_roots(subdirs_from_paths({"A/menu/x", "B/param/y"}));
    CHECK_EQ(two.candidates.size(), size_t(2));
    auto loose = find_content_roots(subdirs_from_paths({"c0000.anibnd.dcx"}));
    CHECK(loose.loose);
    CHECK_EQ(root_label("Option A/PS3_GAME/USRDIR", "x"), std::string("Option A"));
    CHECK_EQ(root_label("PS3_GAME/USRDIR", "fallback"), std::string("fallback"));
}

// ------------------------------------------------------------------------------------- the "needs attention" cases

TEST(problem_name_with_a_bar) {
    ModInfo m = classify_mod(fs::path("nowhere") / "A|B");
    CHECK_EQ(m.problem, Problem::Name);
    CHECK_EQ(std::string(problem_label(Problem::Name)), std::string("Rename its folder"));
}

TEST(problem_no_game_files_without_the_game) {
    th::TempDir d;
    put(d.path(), "Mod/c0000.anibnd.dcx");
    ModInfo m = scan(d / "Mod");
    CHECK_EQ(m.problem, Problem::NoGameFiles);
    CHECK(m.moves.empty());
    CHECK_EQ(std::string(problem_label(m.problem)), std::string("No game files"));
    CHECK(!m.reason.empty());
}

TEST(problem_fix_it_plans_where_loose_files_go) {
    th::TempDir d;
    put(d.path(), "Mod/c0000.anibnd.dcx");                              // the name says: chr/
    put(d.path(), "Mod/mapstudio/m01_00_00_00.msb");                    // the folders say: map/mapstudio/
    put(d.path(), "Mod/wrapper/dp_m01.parambnd.dcx");                   // drawparam
    put(d.path(), "Mod/readme.txt");                                    // notes are left alone
    GameIndex g = fake_game();
    ModInfo m = scan(d / "Mod", &g);
    CHECK_EQ(m.problem, Problem::FixIt);
    CHECK_EQ(std::string(problem_label(m.problem)), std::string("Fix it"));
    CHECK_EQ(m.moves.size(), size_t(3));
    std::map<std::string, std::string> mv;
    for (auto& x : m.moves) mv[x.from] = x.to;
    CHECK_EQ(mv["c0000.anibnd.dcx"], std::string("chr/c0000.anibnd.dcx"));
    CHECK_EQ(mv["mapstudio/m01_00_00_00.msb"], std::string("map/mapstudio/m01_00_00_00.msb"));
    CHECK_EQ(mv["wrapper/dp_m01.parambnd.dcx"], std::string("param/drawparam/dp_m01.parambnd.dcx"));

    // Fix it: the files move inside the mod's folder, the folders left empty go, and the mod is usable
    CHECK_OK(apply_fix(m));
    CHECK(fs::exists(d / "Mod/chr/c0000.anibnd.dcx"));
    CHECK(fs::exists(d / "Mod/map/mapstudio/m01_00_00_00.msb"));
    CHECK(!fs::exists(d / "Mod/mapstudio"));
    CHECK(!fs::exists(d / "Mod/wrapper"));
    CHECK(fs::exists(d / "Mod/readme.txt"));
    ModInfo after = scan(d / "Mod", &g);
    CHECK(after.usable());
    CHECK_EQ(after.kind, Kind::Gameplay);   // chr / param / map layouts
}

TEST(problem_fix_it_refuses_unknown_and_ambiguous_files) {
    GameIndex g = fake_game();
    {   // a file the game does not have
        th::TempDir d;
        put(d.path(), "Mod/c9999.anibnd.dcx");
        ModInfo m = scan(d / "Mod", &g);
        CHECK_EQ(m.problem, Problem::NoGameFiles);
        CHECK(m.reason.find("c9999.anibnd.dcx") != std::string::npos);   // the card names the file
        CHECK(m.reason.find("not one of the game's files") != std::string::npos);
    }
    {   // a file each language has, with no folder to tell which
        th::TempDir d;
        put(d.path(), "Mod/menu.msgbnd.dcx");
        ModInfo m = scan(d / "Mod", &g);
        CHECK_EQ(m.problem, Problem::NoGameFiles);
        CHECK(m.reason.find("more than one place") != std::string::npos);
    }
    {   // ...but a folder tells which
        th::TempDir d;
        put(d.path(), "Mod/eu/menu.msgbnd.dcx");
        ModInfo m = scan(d / "Mod", &g);
        CHECK_EQ(m.problem, Problem::FixIt);
        CHECK_EQ(m.moves[0].to, std::string("msg/eu/menu.msgbnd.dcx"));
    }
    {   // two files to the same place: probably one is a copy of the game's own file
        th::TempDir d;
        put(d.path(), "Mod/c0000.anibnd.dcx");
        put(d.path(), "Mod/backup/c0000.anibnd.dcx");
        ModInfo m = scan(d / "Mod", &g);
        CHECK_EQ(m.problem, Problem::NoGameFiles);
        CHECK(m.reason.find("copy of the game's own file") != std::string::npos);
    }
}

TEST(problem_fix_it_never_overwrites) {
    th::TempDir d;
    put(d.path(), "Mod/c0000.anibnd.dcx", "loose");
    GameIndex g = fake_game();
    ModInfo m = scan(d / "Mod", &g);
    CHECK_EQ(m.problem, Problem::FixIt);
    put(d.path(), "Mod/chr/c0000.anibnd.dcx", "already there");
    auto st = apply_fix(m);
    CHECK_ERR(st, ErrorCode::AlreadyExists);
    CHECK_EQ(th::read_file(d / "Mod/c0000.anibnd.dcx"), std::string("loose"));
    CHECK_EQ(th::read_file(d / "Mod/chr/c0000.anibnd.dcx"), std::string("already there"));
}

TEST(problem_eboot_is_a_changed_program_for_the_games_fix_it) {
    // Soulbrandt 0.2.2 handles changed programs (docs/143 4g); the details are in test_soulbrandt022.cpp.
    th::TempDir d;
    put(d.path(), "Mod/menu/a.tpf");
    put(d.path(), "Mod/EBOOT.BIN");
    ModInfo m = scan(d / "Mod");
    CHECK_EQ(m.problem, Problem::Program);
    CHECK_EQ(std::string(problem_label(m.problem)), std::string("Fix it (changes the program)"));
    th::TempDir d2;   // only inside a game folder it is just a file
    put(d2.path(), "Mod/menu/EBOOT.BIN");
    CHECK(scan(d2 / "Mod").usable());
}

TEST(problem_locked_sdat_and_edat) {
    for (const char* name : {"script/x.luabnd.dcx.sdat", "script/y.edat"}) {
        th::TempDir d;
        put(d.path(), std::string("Mod/") + name, std::string("NPD\0\0rest", 9));
        ModInfo m = scan(d / "Mod");
        CHECK_EQ(m.problem, Problem::Locked);
        CHECK_EQ(m.locked_samples.size(), size_t(1));
    }
    th::TempDir d;   // an unlocked .sdat is fine
    put(d.path(), "Mod/script/x.luabnd.dcx.sdat", "plain script");
    CHECK(scan(d / "Mod").usable());
}

TEST(problem_empty) {
    th::TempDir d;
    put(d.path(), "Mod/menu/readme.txt");   // only notes: nothing for the game
    ModInfo m = scan(d / "Mod");
    CHECK_EQ(m.problem, Problem::Empty);
    th::TempDir d2;
    fs::create_directories(d2 / "Mod/menu");
    CHECK_EQ(scan(d2 / "Mod").problem, Problem::Empty);
}

TEST(problem_too_many_files) {
    th::TempDir d;
    for (int i = 0; i < 6; ++i) put(d.path(), "Mod/menu/f" + std::to_string(i) + ".bin");
    ModInfo m = scan(d / "Mod", nullptr, 4);
    CHECK_EQ(m.problem, Problem::TooManyFiles);
}

// ------------------------------------------------------------------------ files the game never opens

TEST(unused_files_a_backup_folder_at_the_top_is_never_opened) {
    GameIndex g = fake_game();
    th::TempDir d;
    put(d.path(), "Mod/facegen/facegen.fgbnd", "new");
    put(d.path(), "Mod/backup/facegen/facegen.fgbnd", "original");
    ModInfo m = scan(d / "Mod", &g);
    CHECK(m.usable());
    CHECK_EQ(m.files, size_t(1));
    CHECK_EQ(m.unused_files, size_t(1));   // backup/... is in a folder the game does not have
    // a gameplay file kept in a folder the game has not got
    put(d.path(), "Mod/Untouched/param/gameparam/gameparamna.parambnd.dcx");
    ModInfo m2 = scan(d / "Mod", &g);
    CHECK_EQ(m2.unused_files, size_t(2));   // backup/... and Untouched/...
    CHECK_EQ(m2.kind, Kind::Look);          // so they do not make it a gameplay mod
}

TEST(unused_files_an_ending_no_game_file_has) {
    GameIndex g = fake_game();
    th::TempDir d;
    put(d.path(), "Mod/menu/menu.tpf.dcx");
    put(d.path(), "Mod/param/gameparam/gameparamna.parambnd.dcx.bak");   // ends in a way none of the game's files does
    ModInfo m = scan(d / "Mod", &g);
    CHECK_EQ(m.unused_files, size_t(1));
    CHECK_EQ(m.kind, Kind::Look);
    // a new file in a game folder named as the game's are still counts
    th::TempDir d2;
    put(d2.path(), "Mod/param/gameparam/x.parambnd");
    ModInfo m2 = scan(d2 / "Mod", &g);
    CHECK_EQ(m2.files, size_t(1));
    CHECK_EQ(m2.kind, Kind::Gameplay);
}

TEST(unused_files_a_mod_with_nothing_else_has_no_game_files) {
    GameIndex g = fake_game();
    th::TempDir d;
    put(d.path(), "Mod/menu/readme.txt");
    put(d.path(), "Mod/backup/param/gameparam/gameparamna.parambnd.dcx");
    ModInfo m = scan(d / "Mod", &g);
    CHECK_EQ(m.problem, Problem::NoGameFiles);
    CHECK_EQ(m.unused_files, size_t(1));
}

TEST(unused_files_without_the_game_only_unknown_top_folders_count) {
    th::TempDir d;
    put(d.path(), "Mod/menu/a.tpf");
    put(d.path(), "Mod/backup/menu/a.tpf");
    ModInfo m = scan(d / "Mod");
    CHECK_EQ(m.unused_files, size_t(1));
}

TEST(file_list_is_collected_on_request) {
    th::TempDir d;
    put(d.path(), "Mod/PS3_GAME/USRDIR/menu/A.tpf");
    put(d.path(), "Mod/PS3_GAME/USRDIR/param/gameparam/p.bin");
    put(d.path(), "Mod/PS3_GAME/USRDIR/readme.txt");
    ScanOptions o;
    o.collect_files = true;
    ModInfo m = classify_mod(d / "Mod", o);
    CHECK_EQ(m.file_list.size(), size_t(2));
    ModInfo m2 = classify_mod(d / "Mod", {});
    CHECK(m2.file_list.empty());
}

TEST(vocabulary_labels_match_the_games_cards) {
    CHECK_EQ(std::string(problem_label(Problem::TwoVersions)), std::string("Two versions"));
    CHECK_EQ(std::string(problem_label(Problem::Locked)), std::string("Locked files"));
    CHECK_EQ(std::string(problem_label(Problem::Empty)), std::string("Empty"));
    CHECK_EQ(std::string(problem_label(Problem::TooManyFiles)), std::string("Too many files"));
    CHECK_EQ(std::string(kind_label(Kind::Look)), std::string("Look only"));
    CHECK_EQ(std::string(kind_label(Kind::Gameplay)), std::string("Gameplay"));
}

// A game folder built from directory links (the PT-BR pack's ptbr-game links every folder it does not change to the
// disc copy): the index must see the files behind the links, or a mod's param file reads as "never opened".
TEST(game_index_follows_directory_links) {
    th::TempDir root;
    put(root / "disc", "param/gameparam/bullet.param");
    put(root / "game", "msg/na_english/menu.msgbnd.dcx");
    std::error_code ec;
    fs::create_directory_symlink(root / "disc/param", root / "game/param", ec);
    if (ec) {
#ifdef _WIN32
        // symbolic links need Developer Mode; a junction (what the pack makes) needs nothing
        const std::string cmd = "cmd /c mklink /J \"" + (root / "game/param").string() + "\" \"" +
                                (root / "disc/param").string() + "\" >nul 2>nul";
        if (std::system(cmd.c_str()) != 0) return;  // cannot make a link here: nothing to check
#else
        return;
#endif
    }
    GameIndex g = GameIndex::scan(root / "game");
    CHECK(g.game_opens("param/gameparam/bullet.param"));
    CHECK(g.game_opens("msg/na_english/menu.msgbnd.dcx"));
}
