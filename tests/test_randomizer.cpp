// SPDX-License-Identifier: MIT
// The item randomizer on a made-up game (rando_fixture.hpp). The last test also reads a real one when
// DESMM_RANDO_GAME (its USRDIR) and DESMM_RANDO_OUT (where it may write) are set; it does nothing otherwise.
#include <algorithm>
#include <cstdlib>
#include <set>

#include "desmm/sha256.hpp"
#include "rando_fixture.hpp"

using namespace desmm;
using namespace th;

namespace {

struct Game {
    TempDir dir;
    fs::path usr;
    RandoGame g;
    Game() {
        usr = rf::make_game(dir / "disc");
        auto r = load_rando_game(usr);
        CHECK_OK(r);
        if (r.ok()) g = std::move(r.value());
    }
};

RandoLayout roll(const RandoGame& g, unsigned options, uint32_t seed) {
    auto l = rando_generate(g, {options, seed});
    CHECK_OK(l);
    return l.ok() ? l.value() : RandoLayout{};
}

std::set<int> lots_of(const RandoLayout& l) {
    std::set<int> out;
    for (const auto& [ref, item] : l.lots) out.insert(ref.first);
    return out;
}

bool same(const RandoLayout& a, const RandoLayout& b) { return a.lots == b.lots && a.shops == b.shops && a.classes == b.classes; }

}  // namespace

TEST(randomizer_code_round_trip_and_checksum) {
    for (unsigned options = 1; options <= kRandoAll; ++options)
        for (const uint32_t seed : {0u, 1u, 12345u, kRandoSeedMask}) {
            const std::string text = rando_code_text({options, seed});
            CHECK_EQ(text.size(), size_t(9));
            CHECK_EQ(text[4], '-');
            auto back = rando_code_parse(text);
            CHECK_OK(back);
            if (back.ok()) {
                CHECK_EQ(back->options, options);
                CHECK_EQ(back->seed, seed);
            }
        }
    const std::string text = rando_code_text({kRandoAll, 777});
    std::string loose = "  " + text.substr(0, 4) + " " + text.substr(5) + " ";
    for (char& c : loose) c = char(std::tolower(static_cast<unsigned char>(c)));
    CHECK_OK(rando_code_parse(loose));
    const std::string alphabet = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
    for (size_t i = 0; i < text.size(); ++i) {   // every single-character typo is caught
        if (text[i] == '-') continue;
        for (const char c : alphabet) {
            if (c == text[i]) continue;
            std::string typo = text;
            typo[i] = c;
            CHECK(!rando_code_parse(typo).ok());
        }
    }
    CHECK_ERR(rando_code_parse(""), ErrorCode::InvalidArgument);
    CHECK_ERR(rando_code_parse(text + "1"), ErrorCode::InvalidArgument);
    CHECK_ERR(rando_code_parse("K7M2-QX4U"), ErrorCode::InvalidArgument);
}

TEST(randomizer_numbers_are_our_own_and_fixed) {
    RandoRng r(0);
    CHECK_EQ(r.next(), 0xE220A8397B1DCDAFull);   // SplitMix64's published first values for seed 0
    CHECK_EQ(r.next(), 0x6E789E6AA1B965F4ull);
    RandoRng b(5);
    for (int i = 0; i < 1000; ++i) CHECK(b.below(7) < 7);
}

TEST(randomizer_loads_the_game) {
    Game t;
    CHECK_EQ(t.g.classes.size(), size_t(10));
    CHECK_EQ(t.g.key_worlds.count("m03"), size_t(1));
    CHECK_EQ(t.g.key_worlds.count("m04"), size_t(1));
    CHECK_EQ(t.g.key_worlds.count("m05"), size_t(0));   // the eye stone is no key
    CHECK_EQ(t.g.key_worlds.count("m02"), size_t(0));   // only in a comment
    CHECK_EQ(t.g.enemy_lots.at(200000).count("m02_00_00_00"), size_t(1));
    for (const RandoSpot& s : t.g.spots) {
        CHECK(s.map != "m08_00_00_00");
        CHECK_EQ(s.conditional, s.flag == 10308 || s.flag == 11007);
    }
    CHECK_EQ(rando_movable_keys(t.g).size(), size_t(4));
    std::set<int> targets;
    for (const auto& r : rando_key_targets(t.g)) targets.insert(r.first);
    // not the flagged row (6006), the scripted corpse (6007) or the one that is not always there (6008)
    CHECK(targets == std::set<int>({5000, 5001, 5002, 5003, 6000, 6001, 6002, 6003, 6004, 6005}));
    CHECK_EQ(rando_stage("m06_00_00_00"), std::string("2-1"));
    CHECK_EQ(rando_stage("m03_01_00_00"), std::string("4-1"));
}

TEST(randomizer_refuses_other_games) {
    TempDir d;
    CHECK_ERR(load_rando_game(rf::make_game(d / "eu", "BLES00932")), ErrorCode::Unsupported);
    CHECK_ERR(load_rando_game(d / "nothing"), ErrorCode::GameFilesMissing);
    const fs::path usr = rf::make_game(d / "us");
    write_file(usr / path_from_utf8(kRandomizerParamFile), "not an archive");
    CHECK_ERR(load_rando_game(usr), ErrorCode::Unsupported);
}

TEST(randomizer_is_deterministic) {
    Game a, b;
    for (uint32_t seed = 0; seed < 200; ++seed) {
        const RandoLayout x = roll(a.g, kRandoAll, seed), y = roll(b.g, kRandoAll, seed);
        CHECK(same(x, y));
        CHECK(rando_apply(a.g, x) == rando_apply(b.g, y));
    }
    CHECK(!same(roll(a.g, kRandoAll, 1), roll(a.g, kRandoAll, 2)));
    // one option more does not reshuffle what another one did
    CHECK(roll(a.g, kRandoMap, 9).lots == [&] {
        RandoLayout l = roll(a.g, kRandoMap | kRandoShops, 9);
        return l.lots;
    }());
}

TEST(randomizer_each_option_alone) {
    Game t;
    const std::set<int> bosses = {10101, 10110, 10230, 10450, 10550, 10630};
    for (uint32_t seed = 0; seed < 100; ++seed) {
        const RandoLayout map = roll(t.g, kRandoMap, seed);
        CHECK(!map.lots.empty() && map.shops.empty() && map.classes.empty() && map.moved_keys.empty());
        for (const int lot : lots_of(map)) CHECK((lot >= 1000 && lot < 1020) || (lot >= 5000 && lot < 6100));
        const RandoLayout enemies = roll(t.g, kRandoEnemies, seed);
        for (const int lot : lots_of(enemies)) CHECK(lot >= 200000);
        const RandoLayout boss = roll(t.g, kRandoBosses, seed);
        for (const int lot : lots_of(boss)) CHECK(bosses.count(lot));
        const RandoLayout shops = roll(t.g, kRandoShops, seed);
        CHECK(shops.lots.empty() && shops.classes.empty());
        for (const auto& [row, ware] : shops.shops) CHECK(row >= 1000 && row < 1008);   // not the spell vendor, not the trade
        const RandoLayout keys = roll(t.g, kRandoKeys, seed);
        CHECK_EQ(keys.moved_keys.size(), size_t(4));
        CHECK(keys.shops.empty() && keys.classes.empty());
        const RandoLayout start = roll(t.g, kRandoStart, seed);
        CHECK(start.lots.empty() && start.shops.empty());
        for (const auto& [ref, id] : start.classes) {
            const RandoClassRow& c = t.g.classes.at(ref.first);
            if (ref.second < 4) {
                const RandoWeapon& w = t.g.weapons.at(id);
                CHECK(w.need[0] <= c.stats[0] && w.need[1] <= c.stats[1]);   // the class can use it
                CHECK(w.category != 8 && t.g.weapons.at(c.equip[ref.second]).category != 8);   // catalysts stay
                CHECK(id != 70000);
            }
            CHECK(c.equip[ref.second] > 0);   // an empty hand stays empty
            CHECK(id != 969 && c.equip[ref.second] != 969);   // and a bare one bare
        }
    }
    CHECK(!roll(t.g, kRandoEnemies, 3).lots.empty());
    CHECK(!roll(t.g, kRandoBosses, 3).lots.empty());
    CHECK(!roll(t.g, kRandoShops, 3).shops.empty());
    CHECK(!roll(t.g, kRandoStart, 3).classes.empty());
}

TEST(randomizer_never_touches_the_excluded_sources) {
    Game t;
    for (uint32_t seed = 0; seed < 300; ++seed) {
        const RandoLayout l = roll(t.g, kRandoAll, seed);
        for (const int lot : {1016, 1017, 1018, 10217, 10190, 10800}) CHECK_EQ(lots_of(l).count(lot), size_t(0));
        CHECK_EQ(l.shops.count(7000) + l.shops.count(9000), size_t(0));
        for (const auto& [ref, item] : l.lots) {
            CHECK(item.id != 70000);
            CHECK(item.id != 37 && item.id != 38 && item.id != 1033);
        }
        for (const auto& [ref, id] : l.classes) CHECK(ref.first >= 1000);
    }
}

TEST(randomizer_keys_stay_reachable_over_thousands_of_seeds) {
    Game t;
    const auto targets = rando_key_targets(t.g);
    const std::set<std::pair<int, int>> ok(targets.begin(), targets.end());
    const auto keys = rando_movable_keys(t.g);
    int failures = 0;
    for (uint32_t seed = 0; seed < 5000; ++seed) {
        const RandoLayout l = roll(t.g, kRandoAll, seed * 209);
        std::map<int, int> found;
        for (const auto& [id, lot] : t.g.lots)
            for (int k = 0; k < 8; ++k) {
                const auto it = l.lots.find({id, k});
                const RandoItem item = it != l.lots.end() ? it->second : lot.slot[k].item;
                const auto type = t.g.goods_type.find(item.id);
                if (lot.slot[k].weight == 0 || item.category != rf::kGoods || type == t.g.goods_type.end() || type->second != 1) continue;
                ++found[item.id];
                const bool where_it_was = item == lot.slot[k].item;
                if (!where_it_was && !ok.count({id, k})) ++failures;
            }
        for (const auto& ref : keys)
            if (found[t.g.lots.at(ref.first).slot[ref.second].item.id] != 1) ++failures;
        if (!rando_verify(t.g, l).ok()) ++failures;
    }
    CHECK_EQ(failures, 0);
}

TEST(randomizer_check_rejects_bad_layouts_and_rolls_again) {
    Game t;
    RandoLayout bad;
    bad.lots[{10200, 0}] = t.g.lots.at(1000).slot[0].item;   // the key is gone, an item doubled
    CHECK(!rando_verify(t.g, bad).ok());
    RandoLayout swapped;   // the key behind a locked door
    swapped.lots[{10200, 0}] = t.g.lots.at(10504).slot[0].item;
    swapped.lots[{10504, 0}] = t.g.lots.at(10200).slot[0].item;
    CHECK(!rando_verify(t.g, swapped).ok());
    RandoLayout quest;
    quest.lots[{1016, 0}] = t.g.lots.at(1000).slot[0].item;
    quest.lots[{1000, 0}] = t.g.lots.at(1016).slot[0].item;
    CHECK(!rando_verify(t.g, quest).ok());
    int refused = 0;
    auto l = rando_generate(t.g, {kRandoAll, 4}, [&](const RandoLayout&) { return refused++ < 3; });
    CHECK_OK(l);
    if (l.ok()) CHECK_EQ(l->attempt, 3);
    auto again = rando_generate(t.g, {kRandoAll, 4}, [n = 0](const RandoLayout&) mutable { return n++ < 3; });
    CHECK(again.ok() && l.ok() && same(again.value(), l.value()));
    CHECK(!rando_generate(t.g, {kRandoAll, 4}, [](const RandoLayout&) { return true; }).ok());
}

TEST(randomizer_writes_only_what_it_moved) {
    Game t;
    CHECK(rando_apply(t.g, RandoLayout{}) == t.g.archive);
    const RandoCode code{kRandoAll, 42};
    const RandoLayout l = roll(t.g, code.options, code.seed);
    const fs::path out = t.dir / "built";
    CHECK_OK(rando_write_mod(t.g, code, l, out));
    auto marker = rando_read_marker(out);
    CHECK_OK(marker);
    if (marker.ok()) CHECK_EQ(rando_code_text(marker.value()), rando_code_text(code));
    auto plain = dcx_decode(read_file(out / path_from_utf8(kRandomizerParamFile)));
    CHECK_OK(plain);
    if (!plain.ok()) return;
    CHECK_EQ(plain->size(), t.g.archive.size());
    CHECK(plain.value() == rando_apply(t.g, l));
    // read it back as a game: the layout is there
    const fs::path usr = rf::make_game(t.dir / "after");
    fs::copy_file(out / path_from_utf8(kRandomizerParamFile), usr / path_from_utf8(kRandomizerParamFile), fs::copy_options::overwrite_existing);
    auto after = load_rando_game(usr);
    CHECK_OK(after);
    if (!after.ok()) return;
    for (const auto& [ref, item] : l.lots) {
        CHECK(after->lots.at(ref.first).slot[ref.second].item == item);
        CHECK_EQ(after->lots.at(ref.first).event_id, t.g.lots.at(ref.first).event_id);
        CHECK_EQ(after->lots.at(ref.first).slot[ref.second].weight, t.g.lots.at(ref.first).slot[ref.second].weight);
    }
    for (const auto& [row, ware] : l.shops) CHECK(after->shops.at(row).item == ware);
    for (const auto& [ref, id] : l.classes) CHECK_EQ(after->classes.at(ref.first).equip[ref.second], id);
    // the spoiler names things from the game's own text
    const auto spoiler = rando_spoiler(t.g, l);
    CHECK(!spoiler.empty());
    CHECK(std::any_of(spoiler.begin(), spoiler.end(), [](const RandoSpoiler& s) { return s.kind == "key" && s.item.rfind("Goods ", 0) == 0; }));
}

TEST(randomizer_mod_installs_toggles_rerolls_and_uninstalls) {
    Env env;
    rf::make_game(env.root / "disc");
    ManagerOptions o = env.options();
    o.locate.game_dir = path_to_utf8(env.root / "disc");
    auto opened = Manager::open(o);
    CHECK_OK(opened);
    if (!opened.ok()) return;
    Manager& m = *opened.value();
    CHECK(!m.randomizer_state()->installed);
    const RandoCode first{kRandoLight, 7}, second{kRandoAll, 8};
    auto a = m.randomizer_apply(first);
    CHECK_OK(a);
    if (!a.ok()) return;
    CHECK(a->install.enabled);
    CHECK(a->others.empty());
    CHECK(a->install.info.kind == Kind::Gameplay);
    CHECK_EQ(a->install.info.files, size_t(1));
    auto s = m.randomizer_state();
    CHECK(s->installed && s->enabled && s->code_text == rando_code_text(first));
    const auto built = snapshot(env.mods() / "Item Randomizer");
    CHECK_OK(m.set_enabled("Item Randomizer", false));
    CHECK(!m.randomizer_state()->enabled);
    auto b = m.randomizer_apply(second);
    CHECK_OK(b);
    CHECK(b.ok() && b->install.replaced && b->install.enabled);
    CHECK_EQ(m.randomizer_state()->code_text, rando_code_text(second));
    CHECK(snapshot(env.mods() / "Item Randomizer") != built);
    CHECK_OK(m.randomizer_spoiler());
    CHECK_EQ(m.reinstall_plan("Item Randomizer")->why, std::string("generated"));
    // the restore point brings the first one back, byte for byte
    CHECK(b.ok() && m.apply_restore_point(b->install.restore_id).ok());
    CHECK(snapshot(env.mods() / "Item Randomizer") == built);
    CHECK_OK(m.uninstall("Item Randomizer"));
    CHECK(!m.randomizer_state()->installed);
    CHECK(!fs::exists(env.mods() / "Item Randomizer"));
    CHECK_ERR(m.randomizer_spoiler(), ErrorCode::NotFound);
    // a folder of that name the manager did not make is never replaced
    put(env.mods() / "Item Randomizer", "menu/own.tpf.dcx", "mine");
    CHECK(m.randomizer_state()->foreign);
    CHECK_ERR(m.randomizer_apply(first), ErrorCode::AlreadyExists);
    CHECK_EQ(read_file(env.mods() / "Item Randomizer" / "menu" / "own.tpf.dcx"), std::string("mine"));
}

TEST(randomizer_reports_a_second_item_table_mod_and_leaves_it_alone) {
    Env env;
    rf::make_game(env.root / "disc");
    ManagerOptions o = env.options();
    o.locate.game_dir = path_to_utf8(env.root / "disc");
    rf::Tables t = rf::tables();
    for (auto& [id, row] : t.lots)
        if (id >= 1000 && id < 1012) rf::be32(row, 8, 159);   // every one of these now gives something else
    put(env.mods() / "Other Params", kRandomizerParamFile, dcx_encode_edge(rf::parambnd(t)));
    rf::Tables weights = rf::tables();
    rf::be32(weights.weapons[10000], 0, 1);   // touches no item, shop or class row
    put(env.mods() / "Weights Only", kRandomizerParamFile, dcx_encode_edge(rf::parambnd(weights)));
    auto opened = Manager::open(o);
    CHECK_OK(opened);
    if (!opened.ok()) return;
    Manager& m = *opened.value();
    CHECK_OK(m.set_enabled("Other Params", true));
    CHECK_OK(m.set_enabled("Weights Only", true));
    const auto before = snapshot(env.mods() / "Other Params");
    auto a = m.randomizer_apply({kRandoMap, 3});
    CHECK_OK(a);
    if (!a.ok()) return;
    CHECK_EQ(a->others.size(), size_t(1));
    if (!a->others.empty()) {
        CHECK_EQ(a->others[0].name, std::string("Other Params"));
        CHECK(a->others[0].clashing_rows > 0);
    }
    CHECK(snapshot(env.mods() / "Other Params") == before);
}

TEST(randomizer_starts_at_the_top_keeps_the_players_place_and_names_what_is_above) {
    Env env;
    rf::make_game(env.root / "disc");
    ManagerOptions o = env.options();
    o.locate.game_dir = path_to_utf8(env.root / "disc");
    rf::Tables t = rf::tables();
    rf::be32(t.lots[1000], 8, 159);   // one item row changed
    put(env.mods() / "Other Params", kRandomizerParamFile, dcx_encode_edge(rf::parambnd(t)));
    rf::Tables weights = rf::tables();
    rf::be32(weights.weapons[10000], 0, 1);   // no item, shop or class row
    put(env.mods() / "Weights Only", kRandomizerParamFile, dcx_encode_edge(rf::parambnd(weights)));
    put(env.mods() / "Menu Only", "menu/own.tpf.dcx", "made up");
    auto opened = Manager::open(o);
    CHECK_OK(opened);
    if (!opened.ok()) return;
    Manager& m = *opened.value();
    for (const char* n : {"Other Params", "Weights Only", "Menu Only"}) CHECK_OK(m.set_enabled(n, true));
    auto first = [&] { return m.order()->effective.at(0).name; };

    auto a = m.randomizer_apply({kRandoMap, 3});
    CHECK_OK(a);
    CHECK_EQ(first(), std::string(kRandomizerModName));
    CHECK(m.randomizer_state()->above.empty());

    CHECK_OK(m.move(kRandomizerModName, MoveSpec{MoveSpec::Kind::Bottom, 0}));
    const std::vector<std::string> expected{"Other Params"};
    CHECK(m.randomizer_state()->above == expected);
    CHECK_OK(m.randomizer_apply({kRandoAll, 4}));   // a re-roll with other options
    CHECK_EQ(m.order()->effective.back().name, std::string(kRandomizerModName));
    CHECK(m.randomizer_state()->above == expected);

    CHECK_OK(m.set_enabled("Other Params", false));
    CHECK(m.randomizer_state()->above.empty());
    CHECK_OK(m.set_enabled("Other Params", true));
    CHECK_OK(m.set_enabled(kRandomizerModName, false));
    CHECK(m.randomizer_state()->above.empty());   // off: nothing wins over it

    // uninstalled and built again: a new one, so the top
    CHECK_OK(m.uninstall(kRandomizerModName));
    CHECK_OK(m.randomizer_apply({kRandoMap, 5}));
    CHECK_EQ(first(), std::string(kRandomizerModName));
}

TEST(randomizer_travels_in_a_collection_as_its_code) {
    Env a, b;
    rf::make_game(a.root / "disc");
    rf::make_game(b.root / "disc");
    ManagerOptions oa = a.options(), ob = b.options();
    oa.locate.game_dir = path_to_utf8(a.root / "disc");
    ob.locate.game_dir = path_to_utf8(b.root / "disc");
    auto ma = Manager::open(oa), mb = Manager::open(ob);
    CHECK_OK(ma);
    CHECK_OK(mb);
    if (!ma.ok() || !mb.ok()) return;
    CHECK_OK(ma.value()->randomizer_apply({kRandoAll, 99}));
    auto c = ma.value()->export_collection("Friends", "me");
    CHECK_OK(c);
    if (!c.ok()) return;
    CHECK_EQ(c->items.size(), size_t(1));
    CHECK_EQ(c->items[0].id, std::string(kRandomizerId));
    CHECK_EQ(c->items[0].options, "code=" + rando_code_text({kRandoAll, 99}));
    const std::string code = collection_to_code(c.value());
    CHECK(!code.empty());
    auto read = collection_from_code(code);
    CHECK_OK(read);
    if (!read.ok()) return;
    CHECK_EQ(mb.value()->plan_collection(read.value())->items[0].state, std::string("install"));
    CHECK_OK(mb.value()->install_collection(read.value()));
    CHECK_EQ(mb.value()->randomizer_state()->code_text, rando_code_text({kRandoAll, 99}));
    CHECK(snapshot(a.mods() / "Item Randomizer") == snapshot(b.mods() / "Item Randomizer"));   // byte for byte
    CHECK_EQ(mb.value()->plan_collection(read.value())->items[0].state, std::string("present"));
    // another code here: the collection's is applied
    CHECK_OK(mb.value()->randomizer_apply({kRandoMap, 1}));
    CHECK_EQ(mb.value()->plan_collection(read.value())->items[0].state, std::string("install"));
    // a collection made before the randomizer existed reads as it did
    Collection old;
    old.name = "Old";
    CollectionItem it;
    it.name = "Some Mod";
    old.items.push_back(it);
    CHECK_OK(collection_from_code(collection_to_code(old)));
}

TEST(randomizer_on_the_real_game_when_asked) {
    const char* game = std::getenv("DESMM_RANDO_GAME");
    const char* out_dir = std::getenv("DESMM_RANDO_OUT");
    if (!game || !out_dir) return;
    const fs::path usr = path_from_utf8(game), out = path_from_utf8(out_dir);
    auto g = load_rando_game(usr);
    CHECK_OK(g);
    if (!g.ok()) return;
    auto disc = dcx_decode(read_file(usr / path_from_utf8(kRandomizerParamFile)));
    CHECK(disc.ok() && rando_apply(g.value(), RandoLayout{}) == disc.value());
    auto round = dcx_decode(dcx_encode_edge(g->archive));
    CHECK(round.ok() && round.value() == disc.value());
    std::printf("    lots %zu, shops %zu, classes %zu, weapons %zu, treasure spots %zu, drop lots %zu, names %zu\n", g->lots.size(), g->shops.size(),
                g->classes.size(), g->weapons.size(), g->spots.size(), g->enemy_lots.size(), g->item_names.size());
    for (const std::string& w : g->key_worlds) std::printf("    a script asks for a key in %s\n", w.c_str());
    std::printf("    keys that may move:");
    for (const auto& r : rando_movable_keys(g.value())) std::printf(" lot %d (goods %d)", r.first, g->lots.at(r.first).slot[r.second].item.id);
    std::printf("\n    places a key may go: %zu\n", rando_key_targets(g.value()).size());
    int rejected = 0, failed = 0;
    for (uint32_t seed = 0; seed < 3000; ++seed) {
        auto l = rando_generate(g.value(), {kRandoAll, seed});
        if (!l.ok()) ++failed;
        else if (l->attempt) ++rejected;
    }
    CHECK_EQ(failed, 0);
    std::printf("    3000 seeds: %d failed, %d needed a second roll\n", failed, rejected);
    const RandoCode code{kRandoAll, 12345};
    auto l = rando_generate(g.value(), code);
    CHECK_OK(l);
    if (!l.ok()) return;
    CHECK_OK(rando_write_mod(g.value(), code, l.value(), out / "mod"));
    std::printf("    code %s: %zu slots, %zu shop rows, %zu class pieces changed, %zu keys moved\n", rando_code_text(code).c_str(), l->lots.size(),
                l->shops.size(), l->classes.size(), l->moved_keys.size());
    std::printf("    param sha256 %s\n", sha256_hex(read_file(out / "mod" / path_from_utf8(kRandomizerParamFile))).c_str());
    std::string text;
    for (const RandoSpoiler& s : rando_spoiler(g.value(), l.value())) text += s.kind + "\t" + s.where + "\t" + s.item + "\t(was " + s.before + ")\n";
    CHECK_OK(write_file_atomic(out / "spoiler.tsv", text));
}
