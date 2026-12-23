// SPDX-License-Identifier: MIT
// A made-up game in the real file formats, for the randomizer's tests. No game data: every ID's contents are invented.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "desmm/randomizer.hpp"
#include "desmm/texmerge.hpp"
#include "helpers.hpp"

namespace rf {

inline void be16(std::string& s, size_t o, uint32_t v) {
    s[o] = char((v >> 8) & 0xFF);
    s[o + 1] = char(v & 0xFF);
}
inline void be32(std::string& s, size_t o, uint32_t v) {
    be16(s, o, v >> 16);
    be16(s, o + 2, v & 0xFFFF);
}
inline void add32(std::string& s, uint32_t v) {
    s.resize(s.size() + 4);
    be32(s, s.size() - 4, v);
}

struct File {
    int id;
    std::string name, data;
};

inline std::string bnd3(const std::vector<File>& files) {
    std::string out("BND3", 4);
    out.resize(32 + files.size() * 24, '\0');
    out[12] = 0x2E;
    out[13] = 1;
    be32(out, 16, uint32_t(files.size()));
    std::vector<size_t> names;
    for (const File& f : files) {
        names.push_back(out.size());
        out += "N:\\made\\up\\" + f.name;
        out += '\0';
    }
    for (size_t i = 0; i < files.size(); ++i) {
        out.resize((out.size() + 15) / 16 * 16, '\0');
        const size_t e = 32 + i * 24;
        be32(out, e, 0x40000000);
        be32(out, e + 4, uint32_t(files[i].data.size()));
        be32(out, e + 8, uint32_t(out.size()));
        be32(out, e + 12, uint32_t(files[i].id));
        be32(out, e + 16, uint32_t(names[i]));
        be32(out, e + 20, uint32_t(files[i].data.size()));
        out += files[i].data;
    }
    be32(out, 20, uint32_t(names.empty() ? out.size() : names[0]));
    return out;
}

using Rows = std::map<int, std::string>;

inline std::string param(const Rows& rows) {
    std::string out(0x30 + 12 * rows.size(), '\0');
    be16(out, 10, uint32_t(rows.size()));
    size_t i = 0;
    for (const auto& [id, data] : rows) {
        be32(out, 0x30 + 12 * i, uint32_t(id));
        be32(out, 0x30 + 12 * i + 4, uint32_t(out.size()));
        out += data;
        ++i;
    }
    return out;
}

// --- rows ------------------------------------------------------------------------------------------------------------

struct Slot {
    int32_t category, id;
    int num = 1, weight = 100;
};
inline constexpr int32_t kWeapon = 0, kArmour = 0x10000000, kRing = 0x20000000, kGoods = 0x40000000;

inline std::string lot(const std::vector<Slot>& slots, int32_t event_id = -1) {
    std::string r(192, '\0');
    for (int k = 0; k < 8; ++k) be32(r, 4 + 20 * k, 0xFFFFFFFFu);
    for (size_t k = 0; k < slots.size(); ++k) {
        const size_t s = 4 + 20 * k;
        be32(r, s, uint32_t(slots[k].category));
        be32(r, s + 4, uint32_t(slots[k].id));
        be16(r, s + 8, uint32_t(slots[k].num));
        be16(r, s + 10, uint32_t(slots[k].weight));
    }
    be32(r, 176, uint32_t(event_id));
    return r;
}
inline std::string shop(int type, int equip_type, int id, int price, int material = -1, int flag = -1) {
    std::string r(32, '\0');
    r[0] = char(type);
    r[1] = char(equip_type);
    be32(r, 4, uint32_t(id));
    be32(r, 8, uint32_t(price));
    be32(r, 12, uint32_t(material));
    be32(r, 16, uint32_t(flag));
    return r;
}
inline std::string weapon(int category, int str = 0, int dex = 0) {
    std::string r(176, '\0');
    r[6] = char(category);
    r[108] = char(str);
    r[109] = char(dex);
    return r;
}
inline std::string goods(int type) {
    std::string r(64, '\0');
    r[2] = char(type);
    return r;
}
inline std::string npc(const std::vector<int>& lots) {
    std::string r(304, '\0');
    for (size_t k = 0; k < 6; ++k) be32(r, 64 + 4 * k, k < lots.size() ? uint32_t(lots[k]) : 0xFFFFFFFFu);
    return r;
}
inline std::string chara(int str, int dex, const std::vector<int>& equip) {
    std::string r(288, '\0');
    be32(r, 12, uint32_t(str));
    be32(r, 16, uint32_t(dex));
    be32(r, 20, 10);
    be32(r, 24, 10);
    for (size_t f = 0; f < 8; ++f) be32(r, 60 + 4 * f, f < equip.size() ? uint32_t(equip[f]) : 0xFFFFFFFFu);
    return r;
}

// --- a map -----------------------------------------------------------------------------------------------------------

struct Corpse {
    int entity;
    std::vector<int> lots;
};

inline std::string msb(const std::vector<Corpse>& corpses, const std::vector<int>& enemies) {
    std::string out;
    // MODEL (empty), EVENT, PARTS: each section is a name, the entry offsets and the next section's offset
    auto section = [&](const std::string& name, const std::vector<std::string>& entries, bool last) {
        const size_t head = out.size();
        out.resize(head + 12 + 4 * (entries.size() + 1), '\0');
        be32(out, head + 4, uint32_t(out.size()));
        be32(out, head + 8, uint32_t(entries.size() + 1));
        out += name;
        out += '\0';
        for (size_t i = 0; i < entries.size(); ++i) {
            out.resize((out.size() + 3) / 4 * 4, '\0');
            be32(out, head + 12 + 4 * i, uint32_t(out.size()));
            out += entries[i];
        }
        out.resize((out.size() + 3) / 4 * 4, '\0');
        be32(out, head + 12 + 4 * entries.size(), last ? 0 : uint32_t(out.size()));
    };
    std::vector<std::string> events, parts;
    for (size_t i = 0; i < corpses.size(); ++i) {
        std::string e(24, '\0');
        be32(e, 8, 4);
        be32(e, 20, 24);
        std::string t(28, '\0');
        be32(t, 4, uint32_t(i));
        for (int k = 0; k < 5; ++k) be32(t, 8 + 4 * k, size_t(k) < corpses[i].lots.size() ? uint32_t(corpses[i].lots[size_t(k)]) : 0xFFFFFFFFu);
        events.push_back(e + t);
        std::string p(0x64, '\0');
        be32(p, 4, 1);
        be32(p, 0x58, 0x60);
        be32(p, 0x60, uint32_t(corpses[i].entity));
        parts.push_back(p);
    }
    for (const int npc_id : enemies) {
        std::string p(0x60 + 4 + 16, '\0');
        be32(p, 4, 2);
        be32(p, 0x58, 0x60);
        be32(p, 0x5c, 0x64);
        be32(p, 0x60, 0xFFFFFFFFu);
        be32(p, 0x64 + 12, uint32_t(npc_id));
        parts.push_back(p);
    }
    section("MODEL_PARAM_ST", {}, false);
    section("EVENT_PARAM_ST", events, false);
    section("PARTS_PARAM_ST", parts, true);
    return out;
}

inline std::string fmg(const std::map<int, std::string>& names) {
    std::string out(0x1c + 12 * names.size(), '\0');
    be32(out, 0x0c, uint32_t(names.size()));
    be32(out, 0x10, uint32_t(names.size()));
    const size_t table = out.size();
    be32(out, 0x14, uint32_t(table));
    out.resize(table + 4 * names.size(), '\0');
    size_t i = 0;
    for (const auto& [id, name] : names) {
        be32(out, 0x1c + 12 * i, uint32_t(i));
        be32(out, 0x20 + 12 * i, uint32_t(id));
        be32(out, 0x24 + 12 * i, uint32_t(id));
        be32(out, table + 4 * i, uint32_t(out.size()));
        for (const char c : name) {
            out += '\0';
            out += c;
        }
        out.append(2, '\0');
        ++i;
    }
    return out;
}

// --- the game --------------------------------------------------------------------------------------------------------

struct Tables {
    Rows lots, shops, weapons, goods_rows, npcs, classes, armour;
};

inline Tables tables() {
    Tables t;
    for (int id = 100; id < 160; ++id) t.goods_rows[id] = goods(0);
    for (int i = 900; i < 970; ++i) {
        std::string r(144, '\0');
        be16(r, 2, i == 969 ? 0 : uint32_t(i));   // 969 is "nothing worn"
        t.armour[i] = r;
    }
    for (const int id : {9, 14, 40, 43}) t.goods_rows[id] = goods(1);
    for (const int id : {15, 16, 17}) t.goods_rows[id] = goods(3);
    for (const int id : {37, 38, 1033, 9999}) t.goods_rows[id] = goods(0);
    t.weapons = {{10000, weapon(0)},       {10100, weapon(0)},        {20000, weapon(1, 10)}, {21000, weapon(1, 40)}, {22000, weapon(1)},
                 {30000, weapon(10)},      {31000, weapon(10, 0, 30)}, {32000, weapon(10)},    {40000, weapon(11)},    {41000, weapon(11)},
                 {50000, weapon(12)},      {51000, weapon(12, 40)},    {52000, weapon(12)},    {60000, weapon(8)},     {70000, weapon(1)}};
    // treasure of 1-1 (m02_00): goods, weapons, armour, a ring, the quest items
    for (int i = 0; i < 12; ++i) t.lots[1000 + i] = lot({{kGoods, 100 + i}});
    t.lots[1012] = lot({{kWeapon, 22000}});
    t.lots[1013] = lot({{kWeapon, 32000}});
    t.lots[1014] = lot({{kArmour, 500}});
    t.lots[1015] = lot({{kRing, 600}});
    t.lots[1016] = lot({{kGoods, 37}});
    t.lots[1017] = lot({{kGoods, 38}});
    t.lots[1018] = lot({{kGoods, 1033}});
    t.lots[1019] = lot({{kGoods, 120, 3, 60}, {kGoods, 121, 1, 40}});
    // 2-1 and 5-1: the places a key may move to, and some it may not
    for (int i = 0; i < 6; ++i) t.lots[6000 + i] = lot({{kGoods, 130 + i}});
    t.lots[6006] = lot({{kGoods, 136}}, 500);              // tracked by a flag of its own
    t.lots[6007] = lot({{kGoods, 137}});                   // a script turns this corpse on
    t.lots[6008] = lot({{kGoods, 138, 1, 50}, {-1, 0, 0, 50}});   // not there every time
    for (int i = 0; i < 4; ++i) t.lots[5000 + i] = lot({{kGoods, 140 + i}});
    // keys lying in levels
    t.lots[10200] = lot({{kGoods, 9}});
    t.lots[10504] = lot({{kGoods, 14}});
    t.lots[10554] = lot({{kGoods, 40}});
    t.lots[16591] = lot({{kGoods, 43}});
    // Storm Ruler and a gift a script hands out: never touched
    t.lots[10217] = lot({{kWeapon, 70000}});
    t.lots[10190] = lot({{kGoods, 150}});
    // bosses
    int soul = 0;
    for (const int id : {10101, 10110, 10230, 10450, 10550, 10630}) t.lots[id] = lot({{kGoods, 15 + soul++ % 3}}, 700 + soul);
    // the tutorial
    t.lots[10800] = lot({{kGoods, 151}});
    // enemy drops
    for (int i = 0; i < 8; ++i) t.lots[200000 + i] = lot({{kGoods, 100 + 40 + i, 1, 20}, {-1, 0, 0, 80}}, i == 0 ? 900 : -1);
    t.npcs = {{7000, npc({200000, 200001, 200002, 200003})}, {7001, npc({200004, 200005, 200006, 200007})}};
    // shops: item rows, a spell row, a trade
    int row = 1000;
    for (const auto& [type, id] : std::vector<std::pair<int, int>>{{3, 100}, {3, 101}, {0, 10100}, {0, 22000}, {1, 501}, {2, 601}, {3, 102}, {3, 103}})
        t.shops[row] = shop(0, type, id, 100 + (row - 1000) * 10, -1, 800 + row), ++row;
    t.shops[7000] = shop(2, 4, 1, 5000);
    t.shops[9000] = shop(0, 0, 41000, 1, 3);
    // ten classes: melee, bow, shield, catalyst, armour
    for (int i = 0; i < 10; ++i)
        t.classes[1000 + i] = chara(i % 2 ? 12 : 45, i % 2 ? 40 : 12,
                                    {i % 2 ? 10000 : 20000, i % 2 ? 30000 : 60000, 50000, i % 3 ? 40000 : -1, 900 + i, 920 + i, 940 + i, 960 + i});
    t.classes[0] = chara(10, 10, {10000, -1, -1, -1, 1, 2, 3, 4});   // tutorial: never touched
    return t;
}

inline std::string parambnd(const Tables& t) {
    return bnd3({{0, "EquipParamWeapon.param", param(t.weapons)},
                 {1, "EquipParamProtector.param", param(t.armour)},
                 {3, "EquipParamGoods.param", param(t.goods_rows)},
                 {10, "NpcParam.param", param(t.npcs)},
                 {21, "ItemLotParam.param", param(t.lots)},
                 {23, "CharaInitParam.param", param(t.classes)},
                 {27, "ShopLineupParam.param", param(t.shops)}});
}

/// Writes <disc>/PS3_GAME/{PARAM.SFO,USRDIR/...} and returns the USRDIR.
inline fs::path make_game(const fs::path& disc, const std::string& title = "BLUS30443") {
    const fs::path usr = disc / "PS3_GAME" / "USRDIR";
    th::put(disc, "PS3_GAME/PARAM.SFO", "made up " + title);
    th::put(usr, "font/made_up.txt");
    const Tables t = tables();
    th::put(usr, desmm::kRandomizerParamFile, desmm::dcx_encode_edge(parambnd(t)));
    auto corpse = [](int entity, int lot_id) { return Corpse{entity, {lot_id}}; };
    std::vector<Corpse> one;
    for (int i = 0; i < 20; ++i) one.push_back(corpse(10240 + i, 1000 + i));
    one.push_back({-1, {10217}});
    std::vector<Corpse> two;
    for (int i = 0; i < 9; ++i) two.push_back(corpse(11000 + i, 6000 + i));
    std::vector<Corpse> five;
    for (int i = 0; i < 4; ++i) five.push_back(corpse(11100 + i, 5000 + i));
    th::put(usr, "map/mapstudio/m02_00_00_00.msb", msb(one, {7000, 7000}));
    th::put(usr, "map/mapstudio/m03_01_00_00.msb", msb({corpse(10752, 10200)}, {7001}));
    th::put(usr, "map/mapstudio/m04_00_00_00.msb", msb({corpse(10243, 10504), corpse(10798, 10554), corpse(10308, 16591)}, {}));
    th::put(usr, "map/mapstudio/m05_00_00_00.msb", msb(five, {}));
    th::put(usr, "map/mapstudio/m06_00_00_00.msb", msb(two, {}));
    th::put(usr, "map/mapstudio/m08_00_00_00.msb", msb({corpse(1, 10800)}, {}));
    auto script = [&](const std::string& world, const std::string& lua) {
        th::put(usr, "script/" + world + ".luabnd.dcx", desmm::dcx_encode_edge(bnd3({{0, world + ".lua", lua}})));
    };
    script("m02", "-- IsInventoryEquip(TYPE_GOODS, 9) in a comment\n");
    script("m03", "if proxy:IsInventoryEquip(TYPE_GOODS,9) == true then end\n");
    script("m04", "if proxy:IsInventoryEquip( TYPE_GOODS , 14 ) then end\n  proxy:TreasureDispModeChange2( 10308 , true ,SFX)\n");
    script("m05", "proxy:IsInventoryEquip(TYPE_GOODS,9999)\n");
    script("m06", "proxy:EnableObjTreasure( 11007 , false )\n");
    std::map<int, std::string> names;
    for (const auto& [id, r] : t.goods_rows) names[id] = "Goods " + std::to_string(id);
    th::put(usr, "msg/na_english/item.msgbnd.dcx", desmm::dcx_encode_edge(bnd3({{10, "goods.fmg", fmg(names)}})));
    return usr;
}

}  // namespace rf
