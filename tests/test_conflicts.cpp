// SPDX-License-Identifier: MIT
// The conflict index: providers per file, the winner from the current order, wins and losses per mod.
#include "helpers.hpp"
#include "desmm/conflicts.hpp"

using namespace desmm;
using th::Env;
using th::put;

namespace {

const ModConflicts* of(const ConflictIndex& c, const std::string& name) {
    auto it = c.find(name);
    return it == c.mods.end() ? nullptr : &*it;
}

// Three mods that fight over two files.
void three_mods(Env& env) {
    put(env.mods(), "Low/menu/a.tpf", "low-a");
    put(env.mods(), "Low/menu/only-low.tpf", "1");
    put(env.mods(), "Mid/menu/a.tpf", "mid-a");
    put(env.mods(), "Mid/param/gameparam/p.bin", "mid-p");
    put(env.mods(), "High/MENU/A.TPF", "high-a");     // the same file, other letter case
    put(env.mods(), "High/param/gameparam/p.bin", "high-p");
    put(env.mods(), "High/settings.json", "{}");       // beside the folders: nothing the game looks up by path
}

}  // namespace

TEST(conflicts_winner_follows_the_order) {
    Env env;
    three_mods(env);
    auto& m = env.mgr();
    CHECK_OK(m.set_order({{"High", true}, {"Mid", true}, {"Low", true}}));   // the first one wins
    auto c = m.conflicts();
    CHECK_OK(c);
    CHECK_EQ(c->files.size(), size_t(2));
    for (const auto& f : c->files) {
        CHECK_EQ(f.winner, std::string("High"));
        CHECK_EQ(f.providers.front(), std::string("High"));
    }
    const ModConflicts* high = of(c.value(), "High");
    const ModConflicts* mid = of(c.value(), "Mid");
    const ModConflicts* low = of(c.value(), "Low");
    CHECK(high && mid && low);
    CHECK_EQ(high->wins.size(), size_t(2));
    CHECK_EQ(high->loses.size(), size_t(0));
    CHECK_EQ(mid->wins.size(), size_t(0));
    CHECK_EQ(mid->loses.size(), size_t(2));
    CHECK_EQ(low->loses.size(), size_t(1));          // only menu/a.tpf; its other file is not contested
    CHECK_EQ(low->loses[0].path, std::string("menu/a.tpf"));
    CHECK_EQ(low->loses[0].winner, std::string("High"));
    CHECK_EQ(low->provided, size_t(2));
    CHECK_EQ(high->provided, size_t(2));             // settings.json is not part of the index
}

TEST(conflicts_reordering_changes_the_winner) {
    Env env;
    three_mods(env);
    auto& m = env.mgr();
    CHECK_OK(m.set_order({{"Low", true}, {"Mid", true}, {"High", true}}));
    auto c = m.conflicts();
    // menu/a.tpf: Low wins; param/gameparam/p.bin: Mid wins
    for (const auto& f : c->files) {
        if (f.path == "menu/a.tpf") CHECK_EQ(f.winner, std::string("Low"));
        if (f.path == "param/gameparam/p.bin") CHECK_EQ(f.winner, std::string("Mid"));
    }
    CHECK_OK(m.move("High", {MoveSpec::Kind::Top, 0}));
    auto c2 = m.conflicts();
    for (const auto& f : c2->files) CHECK_EQ(f.winner, std::string("High"));
}

TEST(conflicts_only_enabled_mods_take_part_by_default) {
    Env env;
    three_mods(env);
    auto& m = env.mgr();
    CHECK_OK(m.set_order({{"High", false}, {"Mid", true}, {"Low", true}}));   // the winner is off
    auto c = m.conflicts();
    for (const auto& f : c->files) CHECK_EQ(f.winner, std::string("Mid"));   // the next one wins
    CHECK(of(c.value(), "High") == nullptr);
    auto all = m.conflicts(false);                                           // as if all were on
    CHECK(of(all.value(), "High") != nullptr);
    for (const auto& f : all->files) CHECK_EQ(f.winner, std::string("High"));
}

TEST(conflicts_mods_the_game_cannot_use_do_not_take_part) {
    Env env;
    put(env.mods(), "Good/menu/a.tpf");
    put(env.mods(), "Locked/menu/a.tpf");
    put(env.mods(), "Locked/script/x.sdat", std::string("NPD\0\0", 5));
    auto& m = env.mgr();
    CHECK_OK(m.set_order({{"Locked", true}, {"Good", true}}));
    auto c = m.conflicts();
    CHECK(c->files.empty());                       // the locked mod is not used by the game at all
    CHECK(of(c.value(), "Locked") == nullptr);
}

TEST(conflicts_no_overlap_means_an_empty_index) {
    Env env;
    put(env.mods(), "A/menu/a.tpf");
    put(env.mods(), "B/menu/b.tpf");
    auto& m = env.mgr();
    CHECK_OK(m.set_order({{"A", true}, {"B", true}}));
    auto c = m.conflicts();
    CHECK(c->files.empty());
    CHECK_EQ(c->mods.size(), size_t(2));
    CHECK(c->mods[0].wins.empty() && c->mods[0].loses.empty());
}

TEST(conflicts_find_files_through_wrappers) {
    Env env;
    put(env.mods(), "A/PS3_GAME/USRDIR/menu/a.tpf");
    put(env.mods(), "B/Some Wrapper/menu/a.tpf");
    auto& m = env.mgr();
    CHECK_OK(m.set_order({{"B", true}, {"A", true}}));
    auto c = m.conflicts();
    CHECK_EQ(c->files.size(), size_t(1));
    CHECK_EQ(c->files[0].winner, std::string("B"));
}
