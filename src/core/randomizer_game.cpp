// SPDX-License-Identifier: MIT
// Reading the player's game for the randomizer (formats and offsets: docs/item-randomizer.md) and writing the mod.
#include <algorithm>
#include <cctype>
#include <cstring>

#include "desmm/json.hpp"
#include "desmm/randomizer.hpp"
#include "desmm/texmerge.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {
namespace {

uint32_t be32(const std::string& d, size_t o) {
    if (o + 4 > d.size()) return 0;
    const auto* p = reinterpret_cast<const unsigned char*>(d.data() + o);
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}
int32_t bes32(const std::string& d, size_t o) { return int32_t(be32(d, o)); }
uint16_t be16(const std::string& d, size_t o) {
    if (o + 2 > d.size()) return 0;
    return uint16_t((uint16_t(static_cast<unsigned char>(d[o])) << 8) | static_cast<unsigned char>(d[o + 1]));
}
uint8_t u8at(const std::string& d, size_t o) { return o < d.size() ? static_cast<uint8_t>(d[o]) : 0; }
void put_be32(std::string& d, size_t o, uint32_t v) {
    for (int i = 0; i < 4; ++i) d[o + i] = char((v >> (24 - 8 * i)) & 0xFF);
}
std::string cstr(const std::string& d, size_t o) {
    if (o >= d.size()) return {};
    const size_t e = d.find('\0', o);
    return d.substr(o, e == std::string::npos ? std::string::npos : e - o);
}

Diagnostic broken(const std::string& what) {
    return make_error(ErrorCode::Unsupported, what, "The game file " + what + " is not what the randomizer expects.", "Use the North American disc (BLUS30443), unchanged.");
}

struct Entry {
    int id = 0;
    std::string name;   // lower case, after the last path separator
    size_t off = 0, size = 0;
};

// A BND3 table with 24-byte entries, big endian (what the game's archives use).
Result<std::vector<Entry>> entries(const std::string& d, const std::string& what) {
    if (d.size() < 32 || std::memcmp(d.data(), "BND3", 4) != 0) return broken(what);
    const uint32_t n = be32(d, 16);
    if (n == 0 || n > 4096 || 32 + size_t(n) * 24 > d.size()) return broken(what);
    std::vector<Entry> out;
    for (uint32_t i = 0; i < n; ++i) {
        const size_t e = 32 + size_t(i) * 24;
        Entry x;
        x.size = be32(d, e + 4);
        x.off = be32(d, e + 8);
        x.id = bes32(d, e + 12);
        if (uint64_t(x.off) + x.size > d.size()) return broken(what);
        const std::string full = cstr(d, be32(d, e + 16));
        const size_t cut = full.find_last_of("\\/");
        x.name = ascii_lower(cut == std::string::npos ? full : full.substr(cut + 1));
        out.push_back(std::move(x));
    }
    return out;
}

// The rows of one parameter table inside the archive: (id, offset of the row's data in the archive).
Result<std::vector<std::pair<int, size_t>>> param_rows(const std::string& arc, const std::vector<Entry>& table, const std::string& name, size_t row_size) {
    for (const Entry& e : table) {
        if (e.name != name) continue;
        const size_t count = be16(arc, e.off + 10);
        if (!count || 0x30 + count * 12 > e.size) return broken(name);
        std::vector<std::pair<int, size_t>> out;
        for (size_t i = 0; i < count; ++i) {
            const size_t h = e.off + 0x30 + 12 * i;
            const uint32_t data = be32(arc, h + 4);
            if (uint64_t(data) + row_size > e.size) return broken(name);
            out.push_back({bes32(arc, h), e.off + data});
        }
        if (count > 1 && out[1].second - out[0].second != row_size) return broken(name);
        return out;
    }
    return broken(name);
}

Result<std::string> read_game_file(const fs::path& usrdir, const std::string& rel) {
    auto raw = read_text_file(usrdir / path_from_utf8(rel));
    if (!raw.ok()) return make_error(ErrorCode::GameFilesMissing, rel, "A file of your game is missing: " + rel + ".", "Check the game folder in Soulbrandt's setup.");
    auto plain = dcx_decode(raw.value());
    if (!plain.ok()) return broken(rel);
    return std::move(plain.value());
}

// --- maps ------------------------------------------------------------------------------------------------------------

struct MapPart {
    int type = 0, entity = -1, npc = 0;
};

void read_msb(const std::string& d, const std::string& map, RandoGame& g, const std::map<int, std::vector<int>>& npc_lots) {
    std::map<std::string, std::vector<size_t>> sections;
    size_t o = 0;
    for (int guard = 0; guard < 8; ++guard) {
        const uint32_t name = be32(d, o + 4), count = be32(d, o + 8);
        if (!count || count > 100000 || o + 12 + 4 * size_t(count) > d.size()) return;
        std::vector<size_t>& list = sections[cstr(d, name)];
        for (uint32_t i = 0; i + 1 < count; ++i) list.push_back(be32(d, o + 12 + 4 * i));
        o = be32(d, o + 12 + 4 * (count - 1));
        if (!o) break;
    }
    std::vector<MapPart> parts;
    for (const size_t e : sections["PARTS_PARAM_ST"]) {
        MapPart p;
        p.type = bes32(d, e + 4);
        if (const size_t data = be32(d, e + 0x58)) p.entity = bes32(d, e + data);
        if (p.type == 2)
            if (const size_t data = be32(d, e + 0x5c)) p.npc = bes32(d, e + data + 12);
        parts.push_back(p);
    }
    for (const MapPart& p : parts)
        if (p.type == 2)
            if (const auto it = npc_lots.find(p.npc); it != npc_lots.end())
                for (const int lot : it->second) g.enemy_lots[lot].insert(map);
    for (const size_t e : sections["EVENT_PARAM_ST"]) {
        if (bes32(d, e + 8) != 4) continue;   // treasure
        const size_t data = be32(d, e + 20);
        if (!data) continue;
        const int part = bes32(d, e + data + 4);
        if (part < 0 || size_t(part) >= parts.size()) continue;
        RandoSpot s;
        s.map = map;
        s.flag = parts[size_t(part)].entity;
        for (int k = 0; k < 5; ++k)
            if (const int lot = bes32(d, e + data + 8 + 4 * k); lot >= 0) s.lots.push_back(lot);
        if (!s.lots.empty()) g.spots.push_back(std::move(s));
    }
}

// --- scripts ---------------------------------------------------------------------------------------------------------

std::string without_comments(const std::string& lua) {
    std::string out;
    size_t p = 0;
    while (p < lua.size()) {
        size_t e = lua.find('\n', p);
        if (e == std::string::npos) e = lua.size();
        std::string line = lua.substr(p, e - p);
        if (const size_t c = line.find("--"); c != std::string::npos) line.resize(c);
        out += line;
        out += '\n';
        p = e + 1;
    }
    return out;
}

// The arguments of each call of `name`, spaces removed: "name( a , b )" gives {"a","b"}.
std::vector<std::vector<std::string>> calls(const std::string& lua, const std::string& name) {
    std::vector<std::vector<std::string>> out;
    for (size_t p = lua.find(name); p != std::string::npos; p = lua.find(name, p + name.size())) {
        size_t i = p + name.size();
        while (i < lua.size() && (lua[i] == ' ' || lua[i] == '\t')) ++i;
        if (i >= lua.size() || lua[i] != '(') continue;
        std::vector<std::string> args(1);
        for (++i; i < lua.size() && lua[i] != ')' && lua[i] != '\n'; ++i) {
            if (lua[i] == ',') args.emplace_back();
            else if (!std::isspace(static_cast<unsigned char>(lua[i]))) args.back() += lua[i];
        }
        out.push_back(std::move(args));
    }
    return out;
}

int number(const std::string& s) {
    if (s.empty() || s.size() > 8) return -1;
    int v = 0;
    for (const char c : s) {
        if (c < '0' || c > '9') return -1;
        v = v * 10 + (c - '0');
    }
    return v;
}

void read_scripts(const std::string& bnd, const std::vector<Entry>& table, const std::string& world, RandoGame& g) {
    std::set<int> switched;
    for (const Entry& e : table) {
        if (e.name.size() < 4 || e.name.compare(e.name.size() - 4, 4, ".lua") != 0) continue;
        const std::string lua = without_comments(bnd.substr(e.off, e.size));
        for (const char* fn : {"EnableObjTreasure", "TreasureDispModeChange", "TreasureDispModeChange2"})
            for (const auto& a : calls(lua, fn))
                if (number(a[0]) >= 0) switched.insert(number(a[0]));
        for (const auto& a : calls(lua, "IsInventoryEquip")) {
            if (a.size() < 2 || a[0] != "TYPE_GOODS") continue;
            const int id = number(a[1]);
            const auto t = g.goods_type.find(id);
            // a door that asks for a variable, or for a key
            if (id < 0 || (t != g.goods_type.end() && t->second == 1)) g.key_worlds.insert(world);
        }
    }
    for (RandoSpot& s : g.spots)
        if (s.map.compare(0, 3, world) == 0 && switched.count(s.flag)) s.conditional = true;
}

// --- names -----------------------------------------------------------------------------------------------------------

void utf8(std::string& out, uint32_t c) {
    if (c < 0x80) out += char(c);
    else if (c < 0x800) { out += char(0xC0 | (c >> 6)); out += char(0x80 | (c & 63)); }
    else if (c < 0x10000) { out += char(0xE0 | (c >> 12)); out += char(0x80 | ((c >> 6) & 63)); out += char(0x80 | (c & 63)); }
    else { out += char(0xF0 | (c >> 18)); out += char(0x80 | ((c >> 12) & 63)); out += char(0x80 | ((c >> 6) & 63)); out += char(0x80 | (c & 63)); }
}

void read_fmg(const std::string& d, int32_t category, RandoGame& g) {
    const uint32_t groups = be32(d, 0x0c), strings = be32(d, 0x10), table = be32(d, 0x14);
    if (groups > 100000 || strings > 1000000) return;
    for (uint32_t i = 0; i < groups; ++i) {
        const int32_t index = bes32(d, 0x1c + 12 * i), first = bes32(d, 0x20 + 12 * i), last = bes32(d, 0x24 + 12 * i);
        if (index < 0 || last < first || last - first > 100000) continue;
        for (int32_t k = 0; k <= last - first && uint32_t(index + k) < strings; ++k) {
            size_t o = be32(d, table + 4 * size_t(index + k));
            if (!o) continue;
            std::string name;
            for (int n = 0; n < 128 && o + 2 <= d.size(); ++n, o += 2) {
                uint32_t c = be16(d, o);
                if (!c) break;
                if (c >= 0xD800 && c < 0xDC00 && o + 4 <= d.size()) {
                    c = 0x10000 + ((c - 0xD800) << 10) + (be16(d, o + 2) - 0xDC00);
                    o += 2;
                }
                utf8(name, c);
            }
            if (!name.empty()) g.item_names[{category, first + k}] = name;
        }
    }
}

bool file_holds(const fs::path& p, const char* text) {
    auto r = read_text_file(p, 1u << 20);
    return r.ok() && r->find(text) != std::string::npos;
}

}  // namespace

Result<RandoGame> load_rando_game(const fs::path& usrdir) {
    std::error_code ec;
    if (usrdir.empty() || !fs::is_directory(usrdir, ec))
        return make_error(ErrorCode::GameFilesMissing, path_to_utf8(usrdir), "The manager does not know where your game is yet.", "Open Soulbrandt once and finish its setup (it asks for the game folder), then try again.");
    if (!file_holds(usrdir.parent_path() / "PARAM.SFO", kRandomizerTitleId))
        return make_error(ErrorCode::Unsupported, path_to_utf8(usrdir), "The randomizer works with the North American version of the game (BLUS30443) only.",
                          "Your game folder is another version, so nothing was changed.");
    RandoGame g;
    auto arc = read_game_file(usrdir, kRandomizerParamFile);
    if (!arc.ok()) return arc.error();
    g.archive = std::move(arc.value());
    const std::string& a = g.archive;
    auto table = entries(a, kRandomizerParamFile);
    if (!table.ok()) return table.error();

    auto lots = param_rows(a, table.value(), "itemlotparam.param", 192);
    if (!lots.ok()) return lots.error();
    for (const auto& [id, o] : lots.value()) {
        RandoLot& l = g.lots[id];
        l.rows.push_back(o);
        if (l.rows.size() > 1) continue;
        for (int k = 0; k < 8; ++k) {
            const size_t s = o + 4 + 20 * size_t(k);
            l.slot[k].item = {bes32(a, s), bes32(a, s + 4), be16(a, s + 8)};
            l.slot[k].weight = be16(a, s + 10);
            l.slot[k].tendency = be16(a, s + 14) != 0;
        }
        l.event_id = bes32(a, o + 176);
    }
    auto shops = param_rows(a, table.value(), "shoplineupparam.param", 32);
    if (!shops.ok()) return shops.error();
    for (const auto& [id, o] : shops.value())
        g.shops[id] = {o, u8at(a, o), {int32_t(u8at(a, o + 1)), bes32(a, o + 4), bes32(a, o + 8)}, bes32(a, o + 12)};
    auto classes = param_rows(a, table.value(), "charainitparam.param", 288);
    if (!classes.ok()) return classes.error();
    for (const auto& [id, o] : classes.value()) {
        if (id < 1000 || id > 1009) continue;
        RandoClassRow c;
        c.row = o;
        for (int s = 0; s < 4; ++s) c.stats[s] = bes32(a, o + 12 + 4 * size_t(s));
        for (int f = 0; f < kRandoClassFields; ++f) c.equip[f] = bes32(a, o + 60 + 4 * size_t(f));
        g.classes[id] = c;
    }
    auto weapons = param_rows(a, table.value(), "equipparamweapon.param", 176);
    if (!weapons.ok()) return weapons.error();
    for (const auto& [id, o] : weapons.value()) {
        RandoWeapon w;
        w.category = u8at(a, o + 6);
        for (int s = 0; s < 4; ++s) w.need[s] = u8at(a, o + 108 + size_t(s));
        g.weapons[id] = w;
    }
    auto goods = param_rows(a, table.value(), "equipparamgoods.param", 64);
    if (!goods.ok()) return goods.error();
    for (const auto& [id, o] : goods.value()) g.goods_type[id] = u8at(a, o + 2);
    auto armour = param_rows(a, table.value(), "equipparamprotector.param", 144);
    if (!armour.ok()) return armour.error();
    for (const auto& [id, o] : armour.value())
        if (be16(a, o + 2) == 0) g.no_armor.insert(id);
    auto npcs = param_rows(a, table.value(), "npcparam.param", 304);
    if (!npcs.ok()) return npcs.error();
    std::map<int, std::vector<int>> npc_lots;
    for (const auto& [id, o] : npcs.value())
        for (int k = 0; k < 6; ++k)
            if (const int lot = bes32(a, o + 64 + 4 * size_t(k)); lot >= 100000 && g.lots.count(lot)) {
                npc_lots[id].push_back(lot);
                g.enemy_lots[lot];
            }

    std::vector<std::string> maps;
    for (auto it = fs::directory_iterator(usrdir / "map" / "mapstudio", ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const std::string n = ascii_lower(path_to_utf8(it->path().filename()));
        // the worlds of the game: m01 to m06; not the tutorial, the test maps or the extra layouts
        if (n.size() == 16 && n.compare(0, 2, "m0") == 0 && n[2] >= '1' && n[2] <= '6' && n.compare(9, 7, "_00.msb") == 0) maps.push_back(n.substr(0, 12));
    }
    std::sort(maps.begin(), maps.end());
    if (maps.empty()) return make_error(ErrorCode::GameFilesMissing, "map/mapstudio", "The game's maps are missing.", "Check the game folder in Soulbrandt's setup.");
    for (const std::string& m : maps) {
        auto d = read_game_file(usrdir, "map/mapstudio/" + m + ".msb");
        if (!d.ok()) return d.error();
        read_msb(d.value(), m, g, npc_lots);
    }
    std::set<std::string> worlds;
    for (const std::string& m : maps) worlds.insert(m.substr(0, 3));
    for (const std::string& w : worlds) {
        const std::string rel = "script/" + w + ".luabnd.dcx";
        auto d = read_game_file(usrdir, rel);
        if (!d.ok()) return d.error();
        auto t = entries(d.value(), rel);
        if (!t.ok()) return t.error();
        read_scripts(d.value(), t.value(), w, g);
    }

    // names are only for the spoiler list: without them it shows numbers
    if (auto d = read_game_file(usrdir, "msg/na_english/item.msgbnd.dcx"); d.ok())
        if (auto t = entries(d.value(), "item.msgbnd.dcx"); t.ok())
            for (const Entry& e : t.value()) {
                const int32_t category = e.id == 10 ? 0x40000000 : e.id == 11 ? 0 : e.id == 12 ? 0x10000000 : e.id == 13 ? 0x20000000 : -1;
                if (category >= 0) read_fmg(d->substr(e.off, e.size), category, g);
            }
    return g;
}

std::string rando_apply(const RandoGame& g, const RandoLayout& l) {
    std::string a = g.archive;
    for (const auto& [ref, item] : l.lots)
        for (const size_t row : g.lots.at(ref.first).rows) {
            const size_t s = row + 4 + 20 * size_t(ref.second);
            put_be32(a, s, uint32_t(item.category));
            put_be32(a, s + 4, uint32_t(item.id));
            a[s + 8] = char(item.num >> 8);
            a[s + 9] = char(item.num & 0xFF);
        }
    for (const auto& [id, item] : l.shops) {
        const size_t row = g.shops.at(id).row;
        a[row + 1] = char(item.type);
        put_be32(a, row + 4, uint32_t(item.id));
        put_be32(a, row + 8, uint32_t(item.price));
    }
    for (const auto& [ref, id] : l.classes) put_be32(a, g.classes.at(ref.first).row + 60 + 4 * size_t(ref.second), uint32_t(id));
    return a;
}

Status rando_write_mod(const RandoGame& g, const RandoCode& code, const RandoLayout& layout, const fs::path& out) {
    std::error_code ec;
    const fs::path param = out / path_from_utf8(kRandomizerParamFile);
    fs::create_directories(param.parent_path(), ec);
    if (ec) return make_error(ErrorCode::IoError, path_to_utf8(out), "The mod's folder could not be created.", "Check free disk space.");
    if (auto st = write_file_atomic(param, dcx_encode_edge(rando_apply(g, layout))); !st.ok()) return st;
    Json j = Json::object_();
    j.set("code", rando_code_text(code));
    j.set("game", kRandomizerTitleId);
    if (auto st = write_file_atomic(out / kRandomizerMarker, j.dump(2) + "\n"); !st.ok()) return st;
    return write_file_atomic(out / "README.txt", "Item Randomizer, made by Demon's Souls Mod Manager.\nCode: " + rando_code_text(code) +
                                                     "\nBuilt from your own game files. Change or remove it in the Mod Manager.\n");
}

Result<RandoCode> rando_read_marker(const fs::path& folder) {
    auto text = read_text_file(folder / kRandomizerMarker, 1u << 16);
    if (!text.ok()) return make_error(ErrorCode::NotFound, path_to_utf8(folder), "This folder was not made by the randomizer.", "");
    auto j = Json::parse(text.value(), 1u << 16);
    if (!j.ok()) return j.error();
    return rando_code_parse(j->str("code"));
}

Result<RandoOverlap> rando_overlap(const RandoGame& g, const RandoLayout& l, const std::string& other) {
    auto plain = dcx_decode(other);
    if (!plain.ok()) return plain.error();
    const std::string& b = plain.value();
    auto table = entries(b, "gameparam");
    if (!table.ok()) return table.error();
    const std::string ours = rando_apply(g, l);
    auto base_table = entries(g.archive, "gameparam");
    if (!base_table.ok()) return base_table.error();
    RandoOverlap out;
    const struct { const char* name; size_t size; } tables[] = {{"itemlotparam.param", 192}, {"shoplineupparam.param", 32}, {"charainitparam.param", 288}};
    for (const auto& t : tables) {
        auto theirs = param_rows(b, table.value(), t.name, t.size);
        auto base = param_rows(g.archive, base_table.value(), t.name, t.size);
        if (!theirs.ok()) continue;   // the other mod does not carry this table
        if (!base.ok()) return base.error();
        std::map<int, size_t> disc;
        for (const auto& [id, o] : base.value()) disc.emplace(id, o);
        std::set<int> seen;
        for (const auto& [id, o] : theirs.value()) {
            const auto d = disc.find(id);
            if (d == disc.end() || !seen.insert(id).second) continue;
            if (b.compare(o, t.size, g.archive, d->second, t.size) == 0) continue;
            ++out.touches;
            bool clash = false;   // a byte both mods change, to different values
            for (size_t k = 0; k < t.size && !clash; ++k)
                clash = b[o + k] != g.archive[d->second + k] && ours[d->second + k] != g.archive[d->second + k] && b[o + k] != ours[d->second + k];
            if (clash) ++out.rows;
        }
    }
    return out;
}

}  // namespace desmm
