// SPDX-License-Identifier: MIT
// Restore points: automatic and on demand, round trips, undoing a restore, missing sources, the caps.
#include "helpers.hpp"

using namespace desmm;
using th::Env;
using th::file;
using th::put;

namespace {

fs::path zip_of(Env& env, const std::string& name, const std::vector<th::ZEntry>& e) {
    const fs::path p = env.root / ("downloads/" + name);
    th::write_zip(p, e);
    return p;
}

InstallRequest rq(const fs::path& zip, const std::string& name, bool enable = false, bool replace = false) {
    InstallRequest r;
    r.archive = zip;
    r.name = name;
    r.enable = enable;
    r.replace = replace;
    return r;
}

// The mods folder as a comparable value: every file with its hash, plus the order file's text.
std::map<std::string, std::string> whole_state(Env& env) { return th::snapshot(env.mods()); }

}  // namespace

TEST(restore_a_point_records_folders_hashes_and_the_order_file) {
    Env env;
    put(env.mods(), "A/menu/a.tpf", "aaa");
    put(env.mods(), "B/param/gameparam/p.bin", "bbb");
    CHECK_OK(env.mgr().set_order({{"B", true}, {"A", false}}));
    auto p = env.mgr().create_restore_point("my first point");
    CHECK_OK(p);
    CHECK_EQ(p->label, std::string("my first point"));
    CHECK_EQ(p->reason, std::string("manual"));
    CHECK_EQ(p->folders.size(), size_t(2));
    for (const auto& f : p->folders) {
        CHECK_EQ(f.tree_hash.size(), size_t(64));
        CHECK_EQ(f.files, size_t(1));
    }
    CHECK(p->load_order_present);
    const fs::path dir = env.manager() / "restore" / p->id;
    CHECK(fs::exists(dir / "meta.json"));
    CHECK_EQ(th::read_file(dir / "load_order.txt"), th::read_file(env.mods() / "load_order.txt"));   // a copy of load_order
    // the tree hash does not depend on timestamps
    const auto h0 = p->folders[0].tree_hash;
    fs::last_write_time(env.mods() / "A/menu/a.tpf", fs::file_time_type::clock::now() + std::chrono::hours(5));
    auto p2 = env.mgr().create_restore_point("again");
    CHECK_EQ(p2->folders[0].tree_hash, h0);
    // and it does depend on contents
    put(env.mods(), "A/menu/a.tpf", "changed");
    auto p3 = env.mgr().create_restore_point("changed");
    CHECK(p3->folders[0].tree_hash != h0);
}

TEST(restore_points_are_made_automatically_before_every_kind_of_change) {
    Env env;
    auto v1 = zip_of(env, "M.zip", {file("menu/m.tpf", "1")});
    auto v2 = zip_of(env, "M2.zip", {file("menu/m.tpf", "2")});
    auto two = zip_of(env, "T.zip", {file("A/menu/a.tpf", "a"), file("B/menu/b.tpf", "b")});
    CHECK_OK(env.mgr().install_archive(rq(v1, "M")));                  // install
    CHECK_OK(env.mgr().install_archive(rq(v2, "M", false, true)));     // update
    auto t = rq(two, "T");
    t.variant = 0;
    CHECK_OK(env.mgr().install_archive(t));
    CHECK_OK(env.mgr().switch_variant("T", 1));                        // variant switch
    CHECK_OK(env.mgr().uninstall("M"));                                // uninstall
    CHECK_OK(env.mgr().begin_bisection());                             // bisection
    CHECK_OK(env.mgr().create_restore_point("by hand"));               // on demand
    std::vector<std::string> reasons;
    auto all = env.mgr().restore_points();
    for (const auto& p : all.value()) reasons.push_back(p.reason);
    CHECK_EQ(reasons, (std::vector<std::string>{"install", "update", "install", "variant", "uninstall", "bisect", "manual"}));
}

TEST(restore_round_trip_rebuilds_the_mods_folder_and_can_be_undone) {
    Env env;
    auto a1 = zip_of(env, "A1.zip", {file("menu/a.tpf", "a1")});
    auto b1 = zip_of(env, "B1.zip", {file("param/gameparam/b.bin", "b1")});
    CHECK_OK(env.mgr().install_archive(rq(a1, "A", true)));
    CHECK_OK(env.mgr().install_archive(rq(b1, "B", true)));
    put(env.mods(), "Hand/menu/h.tpf", "hand placed");                    // a hand-placed mod too
    CHECK_OK(env.mgr().move("Hand", {MoveSpec::Kind::Top, 0}));
    const auto at_p = whole_state(env);
    auto P = env.mgr().create_restore_point("P");
    CHECK_OK(P);

    // now a lot happens: an update, an uninstall, a new mod, a reorder, an edit made behind the manager's back
    auto a2 = zip_of(env, "A2.zip", {file("menu/a.tpf", "a2"), file("menu/extra.tpf", "extra")});
    auto c1 = zip_of(env, "C1.zip", {file("menu/c.tpf", "c1")});
    CHECK_OK(env.mgr().install_archive(rq(a2, "A", false, true)));
    CHECK_OK(env.mgr().uninstall("B"));
    CHECK_OK(env.mgr().install_archive(rq(c1, "C", true)));
    CHECK_OK(env.mgr().move("C", {MoveSpec::Kind::Top, 0}));
    const auto at_end = whole_state(env);
    CHECK(at_end != at_p);

    auto rep = env.mgr().apply_restore_point(P->id);
    CHECK_OK(rep);
    CHECK(whole_state(env) == at_p);                                      // every file and load_order.txt, byte for byte
    CHECK(fs::exists(env.mods() / "B/param/gameparam/b.bin"));            // the uninstalled mod is back (from the trash)
    CHECK(!fs::exists(env.mods() / "C"));
    CHECK(!fs::exists(env.mods() / "A/menu/extra.tpf"));
    CHECK_EQ(th::read_file(env.mods() / "A/menu/a.tpf"), std::string("a1"));
    CHECK_EQ(th::read_file(env.mods() / "Hand/menu/h.tpf"), std::string("hand placed"));
    CHECK(!rep->undo_id.empty());
    CHECK(!env.mgr().state()->mods.count("C"));                           // the manager's records went back too
    CHECK(env.mgr().state()->mods.count("B"));

    // restoring created a point of what it replaced, so it can be undone
    auto undo = env.mgr().apply_restore_point(rep->undo_id);
    CHECK_OK(undo);
    CHECK(whole_state(env) == at_end);
    // and the restore point itself can be restored again later, after all that
    auto again = env.mgr().apply_restore_point(P->id);
    CHECK_OK(again);
    CHECK(whole_state(env) == at_p);
}

TEST(restore_cannot_bring_back_an_edit_made_behind_the_managers_back) {
    // Only folders an operation moved away are kept. A file the player changes by hand is not tracked, so a point
    // taken before that edit cannot rebuild the old contents: it says so, names the mod, and changes nothing.
    Env env;
    put(env.mods(), "Hand/menu/h.tpf", "original");
    auto P = env.mgr().create_restore_point("P");
    put(env.mods(), "Hand/menu/h.tpf", "edited by the player");
    const auto now_state = whole_state(env);
    auto r = env.mgr().apply_restore_point(P->id);
    CHECK_ERR(r, ErrorCode::RestoreSourceMissing);
    CHECK_EQ(r.error().related, std::vector<std::string>{"Hand"});
    CHECK(whole_state(env) == now_state);
}

TEST(restore_walks_back_through_a_chain_of_operations) {
    Env env;
    auto m1 = zip_of(env, "M1.zip", {file("menu/m.tpf", "v1")});
    auto m2 = zip_of(env, "M2.zip", {file("menu/m.tpf", "v2")});
    auto m3 = zip_of(env, "M3.zip", {file("menu/m.tpf", "v3")});
    CHECK_OK(env.mgr().install_archive(rq(m1, "M")));
    const auto s_v1 = whole_state(env);
    auto p1 = env.mgr().create_restore_point("at v1");
    CHECK_OK(env.mgr().install_archive(rq(m2, "M", false, true)));
    const auto s_v2 = whole_state(env);
    auto p2 = env.mgr().create_restore_point("at v2");
    CHECK_OK(env.mgr().install_archive(rq(m3, "M", false, true)));
    // v1 lives in the restore point of the first update, v2 in the second: both are found by their hash
    CHECK_OK(env.mgr().apply_restore_point(p1->id));
    CHECK(whole_state(env) == s_v1);
    CHECK_OK(env.mgr().apply_restore_point(p2->id));
    CHECK(whole_state(env) == s_v2);
}

TEST(restore_refuses_while_the_game_runs_and_when_a_copy_is_gone) {
    Env env;
    auto z = zip_of(env, "Z.zip", {file("menu/z.tpf", "zzz")});
    CHECK_OK(env.mgr().install_archive(rq(z, "Z", true)));
    auto P = env.mgr().create_restore_point("with Z");
    CHECK_OK(env.mgr().uninstall("Z"));
    const auto without = whole_state(env);
    const int64_t t = env.clock;

    env.running = true;
    CHECK_ERR(env.mgr().apply_restore_point(P->id), ErrorCode::GameRunning);
    env.running = false;
    CHECK(whole_state(env) == without);                                   // nothing changed

    env.clock = t + 9 * 86400;                                            // the trash copy is purged after 7 days
    CHECK_OK(env.mgr().housekeeping());
    auto r = env.mgr().apply_restore_point(P->id);
    CHECK_ERR(r, ErrorCode::RestoreSourceMissing);
    CHECK(!r.error().hint.empty());
    CHECK_EQ(r.error().related, std::vector<std::string>{"Z"});          // names the mod whose copy is gone
    CHECK(whole_state(env) == without);                                   // and changed nothing
    CHECK_ERR(env.mgr().apply_restore_point("no-such-point"), ErrorCode::RestorePointNotFound);
    CHECK_ERR(env.mgr().apply_restore_point("../x"), ErrorCode::RestorePointNotFound);
}

TEST(restore_sets_aside_folders_that_were_not_there_and_keeps_them_in_the_undo_point) {
    Env env;
    put(env.mods(), "Old/menu/o.tpf", "old");
    auto P = env.mgr().create_restore_point("only Old");
    put(env.mods(), "New/menu/n.tpf", "new");
    CHECK_OK(env.mgr().set_enabled("New", true));
    auto rep = env.mgr().apply_restore_point(P->id);
    CHECK_OK(rep);
    CHECK(!fs::exists(env.mods() / "New"));
    CHECK_EQ(rep->set_aside, std::vector<std::string>{"New"});
    CHECK(fs::exists(env.manager() / "restore" / rep->undo_id / "folders/New/menu/n.tpf"));   // moved, not deleted
    CHECK_OK(env.mgr().apply_restore_point(rep->undo_id));
    CHECK_EQ(th::read_file(env.mods() / "New/menu/n.tpf"), std::string("new"));
}

TEST(restore_a_point_with_no_order_file_removes_the_one_made_since) {
    Env env;
    put(env.mods(), "A/menu/a.tpf");
    auto P = env.mgr().create_restore_point("no order file yet");
    CHECK(!P->load_order_present);
    CHECK_OK(env.mgr().set_enabled("A", true));
    CHECK(fs::exists(env.mods() / "load_order.txt"));
    CHECK_OK(env.mgr().apply_restore_point(P->id));
    CHECK(!fs::exists(env.mods() / "load_order.txt"));
}

TEST(restore_drops_a_queued_order_change) {
    Env env;
    put(env.mods(), "A/menu/a.tpf");
    CHECK_OK(env.mgr().set_enabled("A", false));
    auto P = env.mgr().create_restore_point("P");
    env.running = true;
    CHECK_OK(env.mgr().set_enabled("A", true));                 // queued
    CHECK(env.mgr().state()->pending_order.has_value());
    env.running = false;
    env.owned.reset();                                          // (a fresh manager would apply it; keep it queued by reopening while running)
    env.running = true;
    auto& m = env.mgr();
    CHECK(m.state()->pending_order.has_value());
    env.running = false;
    CHECK_OK(m.apply_restore_point(P->id));
    CHECK(!m.state()->pending_order.has_value());
}

TEST(restore_caps_by_count_keep_the_newest_points) {
    Env env;
    auto opt = env.options();
    opt.restore_limits.max_count = 3;
    opt.restore_limits.max_age_days = 0;   // no age limit in this test
    auto mr = Manager::open(opt);
    CHECK_OK(mr);
    auto& m = *mr.value();
    put(env.mods(), "A/menu/a.tpf");
    std::vector<std::string> ids;
    for (int i = 0; i < 6; ++i) {
        env.clock += 10;
        auto p = m.create_restore_point("p" + std::to_string(i));
        CHECK_OK(p);
        ids.push_back(p->id);
    }
    auto pts = m.restore_points();
    CHECK_EQ(pts->size(), size_t(3));
    CHECK_EQ(pts->front().label, std::string("p3"));
    CHECK_EQ(pts->back().label, std::string("p5"));
    CHECK(!fs::exists(env.manager() / "restore" / ids[0]));            // the folders of the old ones are gone from disk
}

TEST(restore_caps_by_age_but_always_keep_the_newest) {
    Env env;
    auto opt = env.options();
    opt.restore_limits.max_count = 50;
    opt.restore_limits.max_age_days = 30;
    auto mr = Manager::open(opt);
    auto& m = *mr.value();
    put(env.mods(), "A/menu/a.tpf");
    CHECK_OK(m.create_restore_point("old one"));
    env.clock += 10 * 86400;
    CHECK_OK(m.create_restore_point("middle"));
    env.clock += 25 * 86400;                         // "old one" is now 35 days old, "middle" 25
    CHECK_OK(m.create_restore_point("new"));
    auto pts = m.restore_points();
    CHECK_EQ(pts->size(), size_t(2));
    CHECK_EQ(pts->front().label, std::string("middle"));
    env.clock += 400 * 86400;                        // everything is ancient, but the newest one is never pruned
    CHECK_OK(m.housekeeping());
    CHECK_EQ(m.restore_points()->size(), size_t(1));
}

TEST(restore_point_ids_are_unique_within_a_second) {
    Env env;
    put(env.mods(), "A/menu/a.tpf");
    auto p1 = env.mgr().create_restore_point("1");
    auto p2 = env.mgr().create_restore_point("2");
    CHECK(p1->id != p2->id);
    CHECK(p1->id < p2->id);   // and they sort in the order they were made
}

TEST(restore_points_can_be_deleted_and_older_ones_still_work) {
    Env env;
    auto& m = env.mgr();
    CHECK_OK(m.install_archive(rq(zip_of(env, "A.zip", {file("menu/a.tpf", "one")}), "A", true)));
    auto kept = m.create_restore_point("with version one");
    CHECK_OK(kept);
    CHECK_OK(m.install_archive(rq(zip_of(env, "A2.zip", {file("menu/a.tpf", "two")}), "A", true, true)));   // the automatic point now holds version one
    CHECK_OK(m.create_restore_point("with version two"));
    std::vector<std::string> others;
    const auto points = m.restore_points();
    for (const auto& p : points.value())
        if (p.id != kept->id) others.push_back(p.id);
    CHECK(others.size() >= 2);
    others.push_back("not-there");
    CHECK_OK(m.delete_restore_points(others));
    CHECK_EQ(m.restore_points()->size(), size_t(1));
    CHECK_EQ(th::read_file(env.mods() / "A/menu/a.tpf"), std::string("two"));   // the mods were not touched
    CHECK_OK(m.apply_restore_point(kept->id));
    CHECK_EQ(th::read_file(env.mods() / "A/menu/a.tpf"), std::string("one"));
    CHECK_OK(m.delete_restore_points({kept->id}));
    CHECK_ERR(m.apply_restore_point(kept->id), ErrorCode::RestorePointNotFound);
}

TEST(a_restore_point_with_an_edited_record_moves_nothing_out_of_its_place) {
    Env env;
    auto& m = env.mgr();
    CHECK_OK(m.install_archive(rq(zip_of(env, "A.zip", {file("menu/a.tpf", "one")}), "A", true)));
    auto kept = m.create_restore_point("with version one");
    CHECK_OK(kept);
    CHECK_OK(m.install_archive(rq(zip_of(env, "A2.zip", {file("menu/a.tpf", "two")}), "A", true, true)));
    std::string holder;
    size_t edited = 0;
    const auto points = m.restore_points();
    for (const auto& p : points.value()) {
        const fs::path meta = env.manager() / "restore" / p.id / "meta.json";
        std::string text = th::read_file(meta);
        if (!p.displaced.empty()) holder = p.id;
        for (size_t at; (at = text.find("\"name\": \"A\"")) != std::string::npos; ++edited) text.replace(at, 11, "\"name\": \"../../../../out\"");
        put(env.manager(), "restore/" + p.id + "/meta.json", text);
    }
    CHECK(edited >= 2);
    CHECK(!holder.empty());
    CHECK_ERR(m.delete_restore_points({holder}), ErrorCode::StateCorrupt);
    CHECK_EQ(th::read_file(env.manager() / "restore" / holder / "folders/A/menu/a.tpf"), std::string("one"));
    CHECK(!fs::exists(env.root / "out"));
    CHECK(!fs::exists(env.manager() / "out"));
}
