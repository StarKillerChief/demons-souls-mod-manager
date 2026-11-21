// SPDX-License-Identifier: MIT
// load_order.txt exactly as docs/143 section 2a defines it, and the queueing of changes while the game runs.
#include "helpers.hpp"
#include "desmm/load_order.hpp"

using namespace desmm;
using th::Env;
using th::put;

namespace {
std::vector<std::string> names(const std::vector<OrderEntry>& v) {
    std::vector<std::string> n;
    for (const auto& e : v) n.push_back(e.name);
    return n;
}
}  // namespace

TEST(order_parse_basic_and_case) {
    auto p = parse_load_order("on HD Textures\noff Old Fonts\nON Rebalanced Weapons\nOff Fixes\n");
    CHECK_EQ(p.entries.size(), size_t(4));
    CHECK_EQ(p.entries[0].name, std::string("HD Textures"));
    CHECK(p.entries[0].on);
    CHECK(!p.entries[1].on);
    CHECK(p.entries[2].on);          // "ON" in any case
    CHECK(!p.entries[3].on);         // "Off" in any case
}

TEST(order_parse_bom_crlf_tab_and_spaces) {
    // a byte order mark, CRLF line ends, a tab between the word and the name, spaces kept inside the name,
    // spaces and tabs at the end of a line dropped
    auto p = parse_load_order("\xEF\xBB\xBF" "on\tTab Mod\r\noff   Spaced   Name  \r\n  on Indented\r\n");
    CHECK_EQ(p.entries.size(), size_t(3));
    CHECK_EQ(p.entries[0].name, std::string("Tab Mod"));
    CHECK_EQ(p.entries[1].name, std::string("Spaced   Name"));   // inside spaces kept, trailing ones not
    CHECK(!p.entries[1].on);
    CHECK_EQ(p.entries[2].name, std::string("Indented"));        // leading blanks before the word are fine
}

TEST(order_parse_ignores_comments_blank_and_unknown_words) {
    auto p = parse_load_order(
        "# a comment\n"
        "\n"
        "   \n"
        "enable Something\n"     // another word: passed over
        "on\n"                   // a word with no name
        "onx NotAWord\n"
        "# on Commented Out\n"
        "on Real\n");
    CHECK_EQ(p.entries.size(), size_t(1));
    CHECK_EQ(p.entries[0].name, std::string("Real"));
    CHECK_EQ(p.unknown_lines, size_t(3));
}

TEST(order_parse_duplicate_counts_once_first_line_wins) {
    auto p = parse_load_order("off Twice\non Other\non Twice\n");
    CHECK_EQ(p.entries.size(), size_t(2));
    CHECK_EQ(p.entries[0].name, std::string("Twice"));
    CHECK(!p.entries[0].on);                // the first line wins
    CHECK_EQ(p.duplicates.size(), size_t(1));
}

TEST(order_names_are_case_sensitive_like_on_disk) {
    auto p = parse_load_order("on Mod\non mod\n");
    CHECK_EQ(p.entries.size(), size_t(2));   // two different names; the game compares them exactly
}

TEST(order_resolve_drops_missing_and_appends_unlisted_a_to_z_off) {
    auto p = parse_load_order("on Zed\non Ghost\noff Alpha\n");
    std::vector<std::string> dropped;
    // folders A to Z, case-insensitive: alpha, Bravo, charlie, Zed
    auto r = resolve_order(p, {"Alpha", "Bravo", "charlie", "Zed"}, &dropped);
    CHECK_EQ(names(r), (std::vector<std::string>{"Zed", "Alpha", "Bravo", "charlie"}));
    CHECK(r[0].on);                // listed: as the file says
    CHECK(!r[1].on);
    CHECK(!r[2].on);               // unlisted folders are off
    CHECK(!r[3].on);
    CHECK_EQ(dropped, std::vector<std::string>{"Ghost"});
}

TEST(order_format_roundtrip_and_header_is_comments) {
    std::vector<OrderEntry> o = {{"B Mod", true}, {"A Mod", false}};
    const std::string text = format_load_order(o);
    CHECK_EQ(text.compare(0, 1, "#"), 0);
    auto p = parse_load_order(text);
    CHECK(p.entries == o);
    CHECK(text.find('\r') == std::string::npos);
}

TEST(order_write_goes_through_new_file_and_rename) {
    th::TempDir d;
    const auto mods = d / "mods";
    put(mods, "A/menu/a.tpf");
    put(mods, "B/menu/b.tpf");
    CHECK_OK(write_order(mods, {{"B", true}, {"A", false}}));
    CHECK(fs::exists(mods / "load_order.txt"));
    CHECK(!fs::exists(mods / "load_order.txt.new"));   // renamed over, nothing left behind
    CHECK(!fs::exists(mods / "load_order.txt.tmp"));
    auto r = read_order(mods);
    CHECK_OK(r);
    CHECK(r.value() == (std::vector<OrderEntry>{{"B", true}, {"A", false}}));
    // overwriting an existing file works too
    CHECK_OK(write_order(mods, {{"A", true}, {"B", true}}));
    CHECK(read_order(mods).value() == (std::vector<OrderEntry>{{"A", true}, {"B", true}}));
}

TEST(order_read_missing_file_is_all_off_a_to_z) {
    th::TempDir d;
    const auto mods = d / "mods";
    put(mods, "zeta/menu/x");
    put(mods, "Alpha/menu/x");
    auto r = read_order(mods);
    CHECK_OK(r);
    CHECK_EQ(names(r.value()), (std::vector<std::string>{"Alpha", "zeta"}));
    CHECK(!r.value()[0].on);
}

TEST(order_edits_enable_and_move) {
    std::vector<OrderEntry> o = {{"A", false}, {"B", false}, {"C", false}, {"D", false}};
    auto e = order_set_enabled(o, "C", true);
    CHECK_OK(e);
    CHECK(e.value()[2].on);
    CHECK_ERR(order_set_enabled(o, "Nope", true), ErrorCode::NotFound);

    auto up = order_move(o, "C", {MoveSpec::Kind::Up, 1});
    CHECK_EQ(names(up.value()), (std::vector<std::string>{"A", "C", "B", "D"}));
    auto up_far = order_move(o, "B", {MoveSpec::Kind::Up, 9});   // clamps at the top
    CHECK_EQ(names(up_far.value()), (std::vector<std::string>{"B", "A", "C", "D"}));
    auto down = order_move(o, "B", {MoveSpec::Kind::Down, 2});
    CHECK_EQ(names(down.value()), (std::vector<std::string>{"A", "C", "D", "B"}));
    auto top = order_move(o, "D", {MoveSpec::Kind::Top, 0});
    CHECK_EQ(names(top.value()), (std::vector<std::string>{"D", "A", "B", "C"}));
    auto bottom = order_move(o, "A", {MoveSpec::Kind::Bottom, 0});
    CHECK_EQ(names(bottom.value()), (std::vector<std::string>{"B", "C", "D", "A"}));
    auto idx = order_move(o, "D", {MoveSpec::Kind::ToIndex, 1});
    CHECK_EQ(names(idx.value()), (std::vector<std::string>{"A", "D", "B", "C"}));
}

TEST(manager_enable_disable_move_write_the_file) {
    Env env;
    put(env.mods(), "A/menu/a.tpf");
    put(env.mods(), "B/menu/b.tpf");
    put(env.mods(), "C/menu/c.tpf");
    auto& m = env.mgr();
    CHECK_OK(m.set_enabled("B", true));
    CHECK_OK(m.move("C", {MoveSpec::Kind::Top, 0}));
    auto o = m.order();
    CHECK_OK(o);
    CHECK_EQ(names(o->file), (std::vector<std::string>{"C", "A", "B"}));
    CHECK(o->file[2].on);
    CHECK(!o->pending.has_value());
    // and it is what the game would read
    auto disk = parse_load_order(th::read_file(env.mods() / "load_order.txt"));
    CHECK_EQ(names(disk.entries), (std::vector<std::string>{"C", "A", "B"}));
    CHECK_ERR(m.set_enabled("Nope", true), ErrorCode::NotFound);
}

TEST(manager_queues_order_changes_while_the_game_runs) {
    Env env(true);   // the game is running
    put(env.mods(), "A/menu/a.tpf");
    put(env.mods(), "B/menu/b.tpf");
    auto& m = env.mgr();
    CHECK_OK(m.set_enabled("A", true));
    CHECK_OK(m.move("B", {MoveSpec::Kind::Top, 0}));

    // load_order.txt was not touched while the game ran
    CHECK(!fs::exists(env.mods() / "load_order.txt"));
    // the change waits in the manager's records, outside the mods folder
    auto st = m.state();
    CHECK(st->pending_order.has_value());
    CHECK(fs::exists(env.manager() / "state.json"));
    // the list shows the effective order, with the queued cards marked
    auto l = m.list();
    CHECK_OK(l);
    CHECK_EQ(l->at(0).info.name, std::string("B"));
    CHECK(l->at(1).info.enabled);
    CHECK(l->at(1).queued);
    CHECK(!l->at(1).file_enabled);

    // still running: applying does nothing
    auto still = m.apply_pending();
    CHECK(still->had_pending);
    CHECK(!still->applied);
    CHECK(!fs::exists(env.mods() / "load_order.txt"));

    // the game closes: the next call applies it
    env.running = false;
    auto done = m.apply_pending();
    CHECK(done->applied);
    CHECK(fs::exists(env.mods() / "load_order.txt"));
    auto disk = parse_load_order(th::read_file(env.mods() / "load_order.txt"));
    CHECK_EQ(names(disk.entries), (std::vector<std::string>{"B", "A"}));
    CHECK(disk.entries[1].on);
    CHECK(!m.state()->pending_order.has_value());
}

TEST(manager_applies_queued_change_when_reopened_after_the_game_closed) {
    Env env(true);
    put(env.mods(), "A/menu/a.tpf");
    CHECK_OK(env.mgr().set_enabled("A", true));
    CHECK(!fs::exists(env.mods() / "load_order.txt"));
    env.owned.reset();       // the manager closes with the change still queued
    env.running = false;
    auto& m = env.mgr();     // opening applies it
    (void)m;
    CHECK(fs::exists(env.mods() / "load_order.txt"));
    CHECK(parse_load_order(th::read_file(env.mods() / "load_order.txt")).entries[0].on);
}

TEST(manager_queue_is_dropped_when_it_equals_the_file_again) {
    Env env(true);
    put(env.mods(), "A/menu/a.tpf");
    auto& m = env.mgr();
    CHECK_OK(m.set_enabled("A", true));
    CHECK(m.state()->pending_order.has_value());
    CHECK_OK(m.set_enabled("A", false));   // back to what the (absent) file already says
    CHECK(!m.state()->pending_order.has_value());
}

TEST(manager_never_writes_our_files_inside_the_mods_folder) {
    Env env;
    put(env.mods(), "A/menu/a.tpf");
    auto& m = env.mgr();
    CHECK_OK(m.set_enabled("A", true));
    CHECK_OK(m.set_meta("A", {std::string("my note"), std::string("red"), std::string("Looks"), {}}));
    CHECK_OK(m.create_restore_point("x"));
    // only mod folders and load_order.txt
    CHECK_EQ(th::mods_entries(env.mods()), (std::vector<std::string>{"A", "load_order.txt"}));
    CHECK(fs::exists(env.manager() / "state.json"));
}
