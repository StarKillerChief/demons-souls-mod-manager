// SPDX-License-Identifier: MIT
// Locator, utilities, records (state.json), adoption of hand-placed mods, check, the C ABI.
#include <algorithm>
#include <set>

#include "desmm/platform.hpp"
#include "desmm/desmm.h"
#include "desmm/json.hpp"
#include "desmm/locator.hpp"
#include "desmm/sha256.hpp"
#include "desmm/state.hpp"
#include "helpers.hpp"

using namespace desmm;
using th::Env;
using th::file;
using th::put;

// ------------------------------------------------------------------------------------------------------- locator

TEST(locator_versions_and_mod_support) {
    CHECK(parse_version_core("0.2.0").has_value());
    CHECK_EQ(compare_version_core("0.2.0", "0.2.0"), 0);
    CHECK_EQ(compare_version_core("0.1.2", "0.2.0"), -1);
    CHECK_EQ(compare_version_core("0.10.0", "0.2.0"), 1);
    CHECK_EQ(compare_version_core("v1.0", "0.9.9"), 1);
    CHECK_EQ(compare_version_core("0.2.0-dev.14+gabc123", "0.2.0"), 0);   // a build toward 0.2.0 has the mods
    CHECK(!parse_version_core("dev").has_value());
}

TEST(locator_portable_install_keeps_data_beside_the_program) {
    th::TempDir d;
    put(d.path(), "prog/Soulbrandt.exe", "MZ");
    put(d.path(), "prog/portable.txt", "");
    put(d.path(), "prog/setup/release-info.txt", "# no git\nversion=0.2.0-dev.7+gabc\ncommit=abc\nexe=Soulbrandt.exe\n");
    LocateOptions o;
    o.program_dir = path_to_utf8(d / "prog");
    o.use_environment = false;
    o.probe_running_process = false;
    o.search_near_executable = false;
    Locations l = locate(o);
    CHECK(l.program_found);
    CHECK(l.portable);
    CHECK(l.data_dir == d / "prog/data");
    CHECK(l.mods_dir == d / "prog/data/mods");
    CHECK(l.manager_dir == d / "prog/data/mods-manager");
    CHECK_EQ(l.version, std::string("0.2.0-dev.7+gabc"));
    CHECK_EQ(l.version_how, std::string("release-info"));
    CHECK(l.mods_supported);
    CHECK(!l.exe_path.empty());
}

TEST(locator_a_new_install_uses_the_one_data_folder_and_old_versions_have_no_mods) {
    th::TempDir d;
    put(d.path(), "prog/Soulbrandt.exe", "MZ");
    put(d.path(), "prog/setup/release-info.txt", "version=0.1.2\n");
    LocateOptions o;
    o.program_dir = path_to_utf8(d / "prog");
    o.use_environment = false;
    o.probe_running_process = false;
    o.search_near_executable = false;
    o.roaming_dir = path_to_utf8(d / "Roaming");
    o.local_dir = path_to_utf8(d / "Local");
    Locations l = locate(o);
    CHECK(!l.portable);
    CHECK_EQ(l.version, std::string("0.1.2"));
    CHECK(!l.mods_supported);
    // Nothing from an earlier version: %LOCALAPPDATA%\Soulbrandt (docs/164). Only computed, nothing is created.
    CHECK(l.data_dir == d / "Local/Soulbrandt");
    CHECK_EQ(l.data_how, std::string("one"));
    CHECK(l.mods_dir == l.data_dir / "mods");
    CHECK(l.manager_dir == l.data_dir / "mods-manager");
    CHECK(!fs::exists(d / "Local/Soulbrandt"));
}

TEST(locator_keeps_the_earlier_versions_settings_folder_when_it_holds_anything) {
    th::TempDir d;
    put(d.path(), "prog/Soulbrandt.exe", "MZ");
    put(d.path(), "prog/setup/release-info.txt", "version=0.2.1\n");
    LocateOptions o;
    o.program_dir = path_to_utf8(d / "prog");
    o.use_environment = false;
    o.probe_running_process = false;
    o.search_near_executable = false;
    o.roaming_dir = path_to_utf8(d / "Roaming");
    o.local_dir = path_to_utf8(d / "Local");
    // An empty old folder does not count.
    fs::create_directories(d / "Roaming/DemonsSoulsRecomp/DemonsSouls");
    CHECK(locate(o).data_dir == d / "Local/Soulbrandt");
    put(d.path(), "Roaming/DemonsSoulsRecomp/DemonsSouls/settings.ini", "[x]\n");
    Locations l = locate(o);
    CHECK(l.data_dir == d / "Roaming/DemonsSoulsRecomp/DemonsSouls");
    CHECK_EQ(l.data_how, std::string("old"));
    CHECK(l.mods_dir == l.data_dir / "mods");
}

TEST(locator_finds_setup_in_the_one_folder_or_in_the_earlier_shared_folder) {
    th::TempDir d;
    put(d.path(), "prog/Soulbrandt.exe", "MZ");
    put(d.path(), "discA/PS3_GAME/USRDIR/font/f.bin");
    put(d.path(), "discA/PS3_GAME/USRDIR/msg/m.bin");
    put(d.path(), "discB/USRDIR/font/f.bin");
    put(d.path(), "discB/USRDIR/msg/m.bin");
    LocateOptions o;
    o.program_dir = path_to_utf8(d / "prog");
    o.use_environment = true;   // the setup folder is only read with the environment (a real run)
    o.probe_running_process = false;
    o.search_near_executable = false;
    o.roaming_dir = path_to_utf8(d / "Roaming");
    o.local_dir = path_to_utf8(d / "Local");
    o.mods_dir = path_to_utf8(d / "mods");
    // 0.2.1 on a new PC: %LOCALAPPDATA%\Soulbrandt\setup-data.
    put(d.path(), "Local/Soulbrandt/setup-data/setup/ready.txt", "game=" + path_to_utf8(d / "discA") + "\n");
    Locations a = locate(o);
    CHECK(a.setup_dir == d / "Local/Soulbrandt/setup-data");
    CHECK(a.game_usrdir == d / "discA/PS3_GAME/USRDIR");
    // Built by an earlier version: its shared folder wins while setup's work is in it.
    put(d.path(), "Local/DemonsSoulsRecomp/setup/ready.txt", "game=" + path_to_utf8(d / "discB") + "\n");
    Locations b = locate(o);
    CHECK(b.setup_dir == d / "Local/DemonsSoulsRecomp");
    CHECK(b.game_usrdir == d / "discB/USRDIR");
}

TEST(locator_an_overridden_mods_folder_keeps_the_managers_files_beside_it) {
    th::TempDir d;
    LocateOptions o;
    o.mods_dir = path_to_utf8(d / "somewhere/mods");
    o.use_environment = false;
    o.probe_running_process = false;
    o.search_near_executable = false;
    Locations l = locate(o);
    CHECK(l.mods_dir_overridden);
    CHECK(l.mods_dir == d / "somewhere/mods");
    CHECK(l.manager_dir == d / "somewhere/mods-manager");   // never the real %APPDATA%
    LocateOptions o2 = o;
    o2.data_dir = path_to_utf8(d / "data");
    CHECK(locate(o2).manager_dir == d / "data/mods-manager");
    LocateOptions o3 = o;
    o3.manager_dir = path_to_utf8(d / "mine");
    CHECK(locate(o3).manager_dir == d / "mine");
}

TEST(locator_finds_the_program_a_few_folders_above_or_by_option_without_an_exe) {
    th::TempDir d;
    LocateOptions o;
    o.program_dir = path_to_utf8(d / "nothing-here");
    o.use_environment = false;
    o.probe_running_process = false;
    o.search_near_executable = false;
    Locations l = locate(o);
    CHECK(l.program_found);          // given explicitly: taken as is
    CHECK(l.exe_path.empty());       // but there is no program file in it
    CHECK(!l.version_known);
    LocateOptions none = o;
    none.program_dir.clear();
    Locations n = locate(none);
    CHECK(!n.program_found);
    CHECK_EQ(n.program_how, std::string("none"));
}

TEST(locator_reads_the_disc_folder_from_setups_ready_txt) {
    th::TempDir d;
    put(d.path(), "prog/Soulbrandt.exe", "MZ");
    put(d.path(), "prog/portable.txt", "");
    put(d.path(), "disc/PS3_GAME/USRDIR/font/f.bin");
    put(d.path(), "disc/PS3_GAME/USRDIR/msg/m.bin");
    put(d.path(), "prog/data/setup-data/setup/ready.txt", "built=1\ngame=" + path_to_utf8(d / "disc") + "\n");
    LocateOptions o;
    o.program_dir = path_to_utf8(d / "prog");
    o.use_environment = false;
    o.probe_running_process = false;
    o.search_near_executable = false;
    Locations l = locate(o);
    CHECK(l.game_usrdir == d / "disc/PS3_GAME/USRDIR");
    CHECK_EQ(l.game_how, std::string("ready.txt"));
    CHECK(usrdir_of(d / "disc/PS3_GAME").empty() == false);
    CHECK(usrdir_of(d / "disc/PS3_GAME/USRDIR") == d / "disc/PS3_GAME/USRDIR");
    CHECK(usrdir_of(d / "prog").empty());
}

// ---------------------------------------------------------------------------------------------------------- util

TEST(util_timestamps_round_trip) {
    CHECK_EQ(format_stamp(0), std::string("19700101-000000"));
    CHECK_EQ(format_stamp(1800000000), std::string("20270115-080000"));
    for (int64_t t : {int64_t(0), int64_t(86399), int64_t(951782400), int64_t(1800000000), int64_t(4102444799)})
        CHECK_EQ(parse_stamp(format_stamp(t)).value_or(-1), t);
    CHECK(!parse_stamp("2026").has_value());
    CHECK(!parse_stamp("20261301-000000").has_value());
}

TEST(util_mod_names) {
    for (const char* ok : {"HD Textures", "Mod v1.2", "Rebalanced (fixed)", "Ünïcode Mod", "a"}) CHECK(valid_mod_name(ok));
    for (const char* bad : {"", "CON", "nul.txt", "a/b", "a\\b", "a:b", "a|b", "a?", "a*", "x.", "x ", " x", ".hidden", "COM3"}) CHECK(!valid_mod_name(bad));
    CHECK(valid_mod_name(sanitize_mod_name("bad:name?.")));
    CHECK(valid_mod_name(sanitize_mod_name("CON")));
    CHECK(valid_mod_name(sanitize_mod_name("")));
    CHECK_EQ(sanitize_mod_name("Cool Mod: v2"), std::string("Cool Mod v2"));
}

TEST(util_sha256_known_answers) {
    CHECK_EQ(sha256_hex(""), std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    CHECK_EQ(sha256_hex("abc"), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    CHECK(is_sha256_hex(sha256_hex("x")));
    CHECK(!is_sha256_hex("xyz"));
}

TEST(util_json_round_trip_and_escapes) {
    Json j = Json::object_();
    j.set("s", "quote \" backslash \\ newline \n tab \t unicode é");
    j.set("n", 42);
    j.set("b", true);
    j.set("a", Json::array_());
    j.set("nothing", Json::null());
    const std::string text = j.dump(0);
    auto back = Json::parse(text);
    CHECK_OK(back);
    CHECK_EQ(back->str("s"), j.str("s"));
    CHECK_EQ(back->int_or("n"), int64_t(42));
    CHECK(back->bool_or("b"));
    CHECK(!Json::parse("{\"a\":").ok());
    CHECK(!Json::parse("[1,2,]").ok());
    CHECK(Json::parse("\xEF\xBB\xBF{\"a\":1}").ok());   // a byte order mark is fine
}

// -------------------------------------------------------------------------------------- records and adoption

TEST(state_hand_placed_mods_are_adopted_as_source_unknown) {
    Env env;
    put(env.mods(), "Hand/menu/h.tpf");
    auto l = env.mgr().list();
    CHECK_OK(l);
    CHECK_EQ(l->size(), size_t(1));
    CHECK(l->at(0).adopted);
    CHECK_EQ(l->at(0).meta.source.kind, std::string("unknown"));
    CHECK(!fs::exists(env.manager() / "state.json"));   // listing writes nothing
}

TEST(state_notes_colors_groups_and_ignored_updates_are_kept_in_state_json) {
    Env env;
    put(env.mods(), "Mod/menu/m.tpf");
    {
        auto& m = env.mgr();
        MetaPatch p;
        p.note = "from the forum";
        p.color = "#aa3322";
        p.group = "Visuals";
        p.ignored_update_version = "2.1.0";
        CHECK_OK(m.set_meta("Mod", p));
        CHECK_ERR(m.set_meta("Nope", p), ErrorCode::NotFound);
    }
    env.owned.reset();
    auto st = env.mgr().state();
    CHECK_EQ(st->mods["Mod"].note, std::string("from the forum"));
    CHECK_EQ(st->mods["Mod"].color, std::string("#aa3322"));
    CHECK_EQ(st->mods["Mod"].group, std::string("Visuals"));
    CHECK_EQ(st->mods["Mod"].ignored_update_version, std::string("2.1.0"));
    auto l = env.mgr().list();
    CHECK(!l->at(0).adopted);
    CHECK_EQ(l->at(0).meta.group, std::string("Visuals"));
    // written through temp + rename: no leftovers
    CHECK_EQ(th::list_dir(env.manager()), std::vector<std::string>{"state.json"});
    // a partial update leaves the other fields alone
    MetaPatch only_note;
    only_note.note = "changed";
    CHECK_OK(env.mgr().set_meta("Mod", only_note));
    CHECK_EQ(env.mgr().state()->mods["Mod"].group, std::string("Visuals"));
}

TEST(state_round_trips_through_json) {
    ManagerState s;
    ModMeta m;
    m.source = {"github", "https://x.invalid/a.zip", "o/r", "v1", "a.zip", 0, 0};
    m.version = "v1";
    m.variant = 1;
    m.variants = {{0, "A", "A"}, {1, "B", "B"}};
    m.archive_sha256 = sha256_hex("z");
    s.mods["Name With Spaces"] = m;
    s.pending_order = std::vector<OrderEntry>{{"X", true}, {"Y", false}};
    auto back = state_from_json(state_to_json(s));
    CHECK_OK(back);
    CHECK_EQ(back->mods.size(), size_t(1));
    CHECK_EQ(back->mods["Name With Spaces"].variants.size(), size_t(2));
    CHECK_EQ(back->mods["Name With Spaces"].source.repo, std::string("o/r"));
    CHECK(back->pending_order.has_value() && back->pending_order->size() == 2);
}

TEST(state_a_damaged_records_file_is_left_untouched_and_reported) {
    Env env;
    put(env.mods(), "A/menu/a.tpf");
    th::write_file(env.manager() / "state.json", "{ this is not json");
    auto m = Manager::open(env.options());
    CHECK_ERR(m, ErrorCode::StateCorrupt);
    CHECK_EQ(th::read_file(env.manager() / "state.json"), std::string("{ this is not json"));
    CHECK(!m.error().hint.empty());
}

// -------------------------------------------------------------------------------------------------------- check

TEST(check_reports_problems_in_plain_language) {
    Env env;
    put(env.mods(), "Good/menu/g.tpf");
    put(env.mods(), "Gameplay/param/gameparam/p.bin");
    put(env.mods(), "Empty/menu/readme.txt");
    put(env.mods(), "Interrupted.new/menu/x.tpf");
    th::write_file(env.mods() / "load_order.txt", "on Good\non Gameplay\non Ghost\non Good\noff Empty\nhello world\n");
    auto r = env.mgr().check();
    CHECK_OK(r);
    std::set<std::string> codes;
    for (const auto& i : r->issues) {
        codes.insert(i.code);
        CHECK(!i.message.empty());
    }
    CHECK(codes.count("order.missing_folder"));
    CHECK(codes.count("order.duplicate"));
    CHECK(codes.count("order.unknown_lines"));
    CHECK(codes.count("mods.leftover_folder"));      // the game would list "Interrupted.new" as a mod
    CHECK(codes.count("mod.empty"));
    CHECK(codes.count("online.offline"));            // a gameplay mod is on
    CHECK(codes.count("soulbrandt.not_found"));
    CHECK(r->ok());                                  // none of these is an error
}

TEST(check_flags_a_soulbrandt_without_mods_support_as_an_error) {
    th::TempDir d;
    put(d.path(), "prog/Soulbrandt.exe", "MZ");
    put(d.path(), "prog/portable.txt", "");
    put(d.path(), "prog/setup/release-info.txt", "version=0.1.2\n");
    ManagerOptions o;
    o.locate.program_dir = path_to_utf8(d / "prog");
    o.locate.data_dir = path_to_utf8(d / "data");
    o.locate.use_environment = false;
    o.locate.probe_running_process = false;
    o.locate.search_near_executable = false;
    o.game_running = [] { return false; };
    auto m = Manager::open(o);
    CHECK_OK(m);
    auto r = m.value()->check();
    CHECK_OK(r);
    CHECK(!r->ok());
}

// ------------------------------------------------------------------------------------------------------ C ABI

namespace {

struct Cap {
    std::vector<std::string> steps;
    double last = -1;
    bool monotonic = true;
};
void cb(const char* step, double percent, uint64_t, uint64_t, const char*, void* user) {
    auto* c = static_cast<Cap*>(user);
    c->steps.push_back(step);
    if (percent < c->last - 1e-9) c->monotonic = false;
    c->last = percent;
}

Json take(char* s) {
    std::string t = s ? s : "";
    desmm_free(s);
    auto j = Json::parse(t);
    return j.ok() ? std::move(j.value()) : Json::object_();
}

std::string abi_options(Env& env) {
    Json o = Json::object_();
    o.set("mods_dir", path_to_utf8(env.mods()));
    o.set("data_dir", path_to_utf8(env.root.path()));
    o.set("use_environment", false);
    o.set("probe_running_process", false);
    o.set("search_near_executable", false);
    return o.dump(0);
}

}  // namespace

TEST(abi_open_where_list_enable_move_and_errors_as_json) {
    CHECK_EQ(desmm_abi_version(), DESMM_ABI_VERSION);
    CHECK_EQ(std::string(desmm_version()), std::string(DESMM_VERSION));   // the number is written once, in CMakeLists.txt
    Env env;
    put(env.mods(), "A/menu/a.tpf");
    put(env.mods(), "B/param/gameparam/b.bin");
    desmm_manager* m = nullptr;
    char* out = nullptr;
    CHECK_EQ(desmm_open(abi_options(env).c_str(), &m, &out), 0);
    CHECK(m != nullptr);
    Json where = take(out);
    CHECK_EQ(where.str("mods_dir"), path_to_utf8(env.mods()));

    CHECK_EQ(desmm_where(m, &out), 0);
    CHECK(take(out).get("soulbrandt") != nullptr);

    CHECK_EQ(desmm_set_enabled(m, "B", 1, &out), 0);
    take(out);
    CHECK_EQ(desmm_move(m, "B", 2, 0, &out), 0);   // to the top
    take(out);
    CHECK_EQ(desmm_list(m, 0, &out), 0);
    Json list = take(out);
    CHECK(list.is_array());
    CHECK_EQ(list.array.size(), size_t(2));
    CHECK_EQ(list.array[0].str("name"), std::string("B"));
    CHECK(list.array[0].bool_or("enabled"));
    CHECK_EQ(list.array[0].str("kind"), std::string("gameplay"));
    CHECK(!list.array[0].bool_or("online"));
    CHECK_EQ(list.array[1].str("kind"), std::string("look"));
    CHECK(list.array[1].bool_or("online"));

    // errors: a code, a plain message, a hint
    int rc = desmm_set_enabled(m, "Nope", 1, &out);
    CHECK_EQ(rc, int(DESMM_ERR_NOT_FOUND));
    Json err = take(out);
    CHECK(err.get("error") != nullptr);
    CHECK_EQ(err.get("error")->int_or("code_number"), int64_t(rc));
    CHECK_EQ(err.get("error")->str("code"), std::string("not_found"));
    CHECK(!err.get("error")->str("message").empty());
    CHECK(!err.get("error")->str("hint").empty());
    CHECK_EQ(desmm_set_enabled(nullptr, "A", 1, &out), int(DESMM_ERR_INVALID_ARGUMENT));
    take(out);
    CHECK_EQ(desmm_move(m, "A", 99, 0, &out), int(DESMM_ERR_INVALID_ARGUMENT));
    take(out);
    CHECK_EQ(desmm_set_order(m, "not json", &out), int(DESMM_ERR_INVALID_ARGUMENT));
    take(out);
    desmm_close(m);
}

TEST(abi_install_with_progress_variants_and_cancel) {
    const ScopedProcessProbe no_game([](const std::string&) { return false; });   // whatever runs on this PC
    Env env;
    th::write_zip(env.root / "dl/Pick.zip", {file("One/menu/a.tpf", "1"), file("Two/menu/b.tpf", "2")});
    th::write_zip(env.root / "dl/Plain.zip", {file("menu/p.tpf", std::string(2 << 20, 'p'))});
    desmm_manager* m = nullptr;
    char* out = nullptr;
    CHECK_EQ(desmm_open(abi_options(env).c_str(), &m, &out), 0);
    take(out);

    // several versions: code 9 and the choices
    Json rq = Json::object_();
    rq.set("archive", path_to_utf8(env.root / "dl/Pick.zip"));
    rq.set("name", "Pick");
    Cap cap;
    int rc = desmm_install(m, rq.dump(0).c_str(), cb, &cap, nullptr, &out);
    CHECK_EQ(rc, int(DESMM_NEEDS_VARIANT));
    Json need = take(out);
    CHECK_EQ(need.str("status"), std::string("needs_variant"));
    CHECK_EQ(need.get("analysis")->get("variants")->array.size(), size_t(2));
    CHECK(!fs::exists(env.mods() / "Pick"));
    // the caller picks
    rq.set("variant", 1);
    CHECK_EQ(desmm_install(m, rq.dump(0).c_str(), cb, &cap, nullptr, &out), 0);
    Json done = take(out);
    CHECK_EQ(done.str("status"), std::string("installed"));
    CHECK(fs::exists(env.mods() / "Pick/menu/b.tpf"));
    CHECK(cap.monotonic);
    CHECK(!cap.steps.empty());
    CHECK(std::count(cap.steps.begin(), cap.steps.end(), std::string("extract")) > 0);
    CHECK(std::count(cap.steps.begin(), cap.steps.end(), std::string("swap")) > 0);
    CHECK_EQ(desmm_switch_variant(m, "Pick", 0, cb, &cap, nullptr, &out), 0);
    take(out);
    CHECK(fs::exists(env.mods() / "Pick/menu/a.tpf"));

    // cancel token
    desmm_cancel* tok = desmm_cancel_create();
    desmm_cancel_request(tok);
    Json rq2 = Json::object_();
    rq2.set("archive", path_to_utf8(env.root / "dl/Plain.zip"));
    rq2.set("name", "Plain");
    rc = desmm_install(m, rq2.dump(0).c_str(), nullptr, nullptr, tok, &out);
    CHECK_EQ(rc, int(DESMM_ERR_CANCELLED));
    CHECK_EQ(take(out).get("error")->str("code"), std::string("cancelled"));
    CHECK(!fs::exists(env.mods() / "Plain"));
    desmm_cancel_destroy(tok);

    // split archives are refused with their own code; a truncated .rar is an error, never an install
    th::write_file(env.root / "dl/x.part2.rar", std::string("Rar!\x1A\x07\x01\x00", 8));
    Json rq3 = Json::object_();
    rq3.set("archive", path_to_utf8(env.root / "dl/x.part2.rar"));
    CHECK_EQ(desmm_install(m, rq3.dump(0).c_str(), nullptr, nullptr, nullptr, &out), 33);
    take(out);
    th::write_file(env.root / "dl/x.rar", std::string("Rar!\x1A\x07\x01\x00", 8));
    rq3.set("archive", path_to_utf8(env.root / "dl/x.rar"));
    CHECK(desmm_install(m, rq3.dump(0).c_str(), nullptr, nullptr, nullptr, &out) != 0);
    take(out);

    // restore points and the rest of the surface
    CHECK_EQ(desmm_restore_list(m, &out), 0);
    CHECK(take(out).array.size() >= 2);
    CHECK_EQ(desmm_restore_create(m, "by hand", nullptr, nullptr, nullptr, &out), 0);
    Json pt = take(out);
    CHECK_EQ(desmm_uninstall(m, "Pick", nullptr, nullptr, nullptr, &out), 0);
    take(out);
    CHECK(!fs::exists(env.mods() / "Pick"));
    CHECK_EQ(desmm_restore_apply(m, pt.str("id").c_str(), nullptr, nullptr, nullptr, &out), 0);
    take(out);
    CHECK(fs::exists(env.mods() / "Pick/menu/a.tpf"));
    CHECK_EQ(desmm_conflicts(m, 1, &out), 0);
    take(out);
    CHECK_EQ(desmm_check(m, &out), 0);
    take(out);
    CHECK_EQ(desmm_state(m, &out), 0);
    take(out);
    CHECK_EQ(desmm_set_meta(m, "Pick", "{\"note\":\"hi\"}", &out), 0);
    take(out);
    CHECK_EQ(desmm_apply_pending(m, &out), 0);
    take(out);
    CHECK_EQ(desmm_housekeeping(m, &out), 0);
    take(out);
    CHECK_EQ(desmm_analyze(m, path_to_utf8(env.root / "dl/Pick.zip").c_str(), &out), 0);
    CHECK(take(out).get("needs_choice")->boolean);
    CHECK_EQ(desmm_order(m, &out), 0);
    take(out);
    CHECK_EQ(desmm_set_order(m, "[{\"name\":\"Pick\",\"on\":true}]", &out), 0);
    take(out);
    desmm_close(m);
}

TEST(abi_two_managers_do_not_share_anything) {
    Env a, b;
    put(a.mods(), "OnlyInA/menu/x.tpf");
    desmm_manager *ma = nullptr, *mb = nullptr;
    char* out = nullptr;
    CHECK_EQ(desmm_open(abi_options(a).c_str(), &ma, &out), 0);
    take(out);
    CHECK_EQ(desmm_open(abi_options(b).c_str(), &mb, &out), 0);
    take(out);
    CHECK_EQ(desmm_list(ma, 0, &out), 0);
    CHECK_EQ(take(out).array.size(), size_t(1));
    CHECK_EQ(desmm_list(mb, 0, &out), 0);
    CHECK_EQ(take(out).array.size(), size_t(0));
    desmm_close(ma);
    desmm_close(mb);
}

TEST(abi_catalog_sources_refresh_plan_and_errors_as_json) {
    Env env;
    put(env.root.path(), "index.json",
        R"({"schema":1,"mods":[{"id":"nx","name":"Nexus mod","source":{"kind":"nexus","mod_id":7}},{"id":"a","name":"A","source":{"kind":"github","repo":"o/a"}}]})");
    desmm_manager* m = nullptr;
    char* out = nullptr;
    CHECK_EQ(desmm_open(abi_options(env).c_str(), &m, &out), 0);
    take(out);
    // sources: a local file is fine, an http address is refused with the insecure-url code
    const std::string good = "[{\"url\":" + Json::string_(path_to_utf8(env.root / "index.json")).dump() + ",\"enabled\":true}]";
    CHECK_EQ(desmm_catalog_set_sources(m, good.c_str(), &out), 0);
    take(out);
    CHECK_EQ(desmm_catalog_set_sources(m, "[{\"url\":\"http://x.invalid/i.json\"}]", &out), DESMM_ERR_INSECURE_URL);
    CHECK(take(out).get("error") != nullptr);
    CHECK_EQ(desmm_catalog_sources(m, &out), 0);
    CHECK_EQ(take(out).get("sources")->array.size(), size_t(1));
    // refresh from the saved copies and files only (no network): the built-in PT-BR entry plus the two
    CHECK_EQ(desmm_catalog_refresh(m, 0, nullptr, nullptr, nullptr, &out), 0);
    Json cat = take(out);
    CHECK_EQ(cat.get("entries")->array.size(), size_t(4));
    CHECK_EQ(cat.get("entries")->array[0].str("id"), std::string("ptbr"));
    CHECK(cat.get("entries")->array[0].bool_or("installable"));
    // Nexus needs the player's key (none here)
    CHECK_EQ(desmm_install_catalog(m, R"({"id":"nx"})", nullptr, nullptr, nullptr, &out), DESMM_ERR_NEXUS_SIGN_IN);
    CHECK(take(out).get("error") != nullptr);
    CHECK_EQ(desmm_install_catalog(m, "not json", nullptr, nullptr, nullptr, &out), DESMM_ERR_INVALID_ARGUMENT);
    take(out);
    // updates: nothing installed from a source, so nothing is asked of the network
    CHECK_EQ(desmm_check_updates(m, nullptr, nullptr, nullptr, &out), 0);
    CHECK_EQ(take(out).get("updates")->array.size(), size_t(0));
    CHECK_EQ(desmm_update(m, "Nope", 0, nullptr, nullptr, nullptr, &out), DESMM_ERR_UNSUPPORTED);
    take(out);
    // collections: a code made from a file plans as "unknown" for a mod that is nowhere
    CHECK_EQ(desmm_collection_export(m, "Mine", "me", &out), DESMM_ERR_INVALID_ARGUMENT);   // no mods yet
    take(out);
    put(env.mods(), "Hand/menu/a.tpf");
    CHECK_EQ(desmm_collection_export(m, "Mine", "me", &out), 0);
    Json share = take(out);
    CHECK(!share.str("code").empty());
    CHECK_EQ(desmm_collection_plan(m, share.str("code").c_str(), &out), 0);
    Json plan = take(out);
    CHECK_EQ(plan.get("items")->array[0].str("state"), std::string("present"));   // the folder is there already
    CHECK_EQ(desmm_collection_plan(m, share.str("file").c_str(), &out), 0);
    take(out);
    CHECK_EQ(desmm_collection_plan(m, "garbage", &out), DESMM_ERR_INVALID_ARGUMENT);
    take(out);
    desmm_close(m);
}

TEST(mod_title_of_a_downloaded_file_drops_what_nexus_added) {
    const std::pair<const char*, const char*> cases[] = {
        {"Icons And Fonts V1.2 990 v1.2 2026-09-13T17-14Z 5e86luEcm", "Icons And Fonts"},
        {"Royal HUD - Big Status Icons-57-1-5-2-1745425225", "Royal HUD - Big Status Icons"},
        {"Rusted Embers 0.6.8 122 1 2026-08-06T19-50Z 2wBf7yStH", "Rusted Embers"},
        {"soul-values.7z-51-1-2-0-1637676369", "soul-values"},
        {"Pickup Icons 1737 2.1 2026-09-26T19-15Z nUt1ZkvO (2)", "Pickup Icons"},
        {"Warpmod (bug fixes)-32-0-3-1677202759", "Better Archstones"},
        {"DeSPatcher-44-v0-1-1620368001", "Storm Ruler Anywhere"},
        {"Customizable Keyboard And Mouse Icons V1.2 179 v1.2 2026-09-13T17-14Z 5e86luEcm", "Customizable Keyboard and Mouse Icons for Demon's Souls"},
        {"My mod v2", "My mod v2"},
        {"Dark Souls 2", "Dark Souls 2"},
        {"backup-2024-01-05", "backup-2024-01-05"},
    };
    for (const auto& [file, title] : cases) CHECK_EQ(mod_title_of_file(file), std::string(title));
}

// the one test of the real detector: it asks about this very program and about one that does not exist, so what the game is
// doing does not matter
TEST(platform_the_real_process_detector_finds_a_running_program_and_no_other) {
    CHECK(is_process_running("desmm_tests.exe"));
    CHECK(is_process_running("DESMM_Tests.EXE"));
    CHECK(!is_process_running("desmm-no-such-program.exe"));
    const auto path = running_process_path("desmm_tests.exe");
    CHECK(path.has_value());
    CHECK(path && ascii_lower(*path).find("desmm_tests.exe") != std::string::npos);
    {
        const ScopedProcessProbe only_this([](const std::string& n) { return n == "made-up.exe"; });
        CHECK(is_process_running("made-up.exe") && !is_process_running("desmm_tests.exe") && !running_process_path("desmm_tests.exe"));
    }
    CHECK(is_process_running("desmm_tests.exe"));
}

TEST(util_json_nested_too_deeply_is_refused_not_a_crash) {
    for (const std::string& t : {std::string(100000, '['), [] { std::string o; for (int i = 0; i < 100000; ++i) o += "{\"a\":"; return o; }()}) CHECK(!Json::parse(t).ok());
}
