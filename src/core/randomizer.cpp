// SPDX-License-Identifier: MIT
// The randomizer's own part: the code, the random numbers, the shuffle and the check. Nothing here reads a file.
#include "desmm/randomizer.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>

namespace desmm {

namespace {

constexpr unsigned kFormat = 1;
const char kAlphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";

// CRC-10 (x^10+x^9+x^5+x^4+x+1) over the 30 bits before it: every one-character typo changes it.
unsigned crc10(uint64_t bits) {
    unsigned crc = 0x3FF;
    for (int i = 29; i >= 0; --i) {
        const unsigned in = unsigned((bits >> i) & 1) ^ ((crc >> 9) & 1);
        crc = (crc << 1) & 0x3FF;
        if (in) crc ^= 0x233;
    }
    return crc;
}

Diagnostic bad_code() {
    return make_error(ErrorCode::InvalidArgument, "randomizer", "That randomizer code is not right. A character may have been mistyped.", "Ask for the code again, or copy and paste it.");
}

}  // namespace

std::string rando_code_text(const RandoCode& c) {
    const uint64_t body = (uint64_t(kFormat) << 26) | (uint64_t(c.options & kRandoAll) << 20) | (c.seed & kRandoSeedMask);
    const uint64_t all = (body << 10) | crc10(body);
    std::string out;
    for (int i = 7; i >= 0; --i) {
        out.push_back(kAlphabet[(all >> (5 * i)) & 31]);
        if (i == 4) out.push_back('-');
    }
    return out;
}

Result<RandoCode> rando_code_parse(const std::string& text) {
    uint64_t all = 0;
    int n = 0;
    for (const char ch : text) {
        if (ch == '-' || std::isspace(static_cast<unsigned char>(ch))) continue;
        char c = char(std::toupper(static_cast<unsigned char>(ch)));
        if (c == 'O') c = '0';
        if (c == 'I' || c == 'L') c = '1';
        const char* p = c ? std::strchr(kAlphabet, c) : nullptr;
        if (!p || ++n > 8) return bad_code();
        all = (all << 5) | uint64_t(p - kAlphabet);
    }
    if (n != 8) return bad_code();
    const uint64_t body = all >> 10;
    if (crc10(body) != (all & 0x3FF)) return bad_code();
    if ((body >> 26) != kFormat)
        return make_error(ErrorCode::Unsupported, "randomizer", "That code was made by a newer version of the Mod Manager.", "Update the Mod Manager and paste the code again.");
    RandoCode c;
    c.options = unsigned(body >> 20) & kRandoAll;
    c.seed = uint32_t(body) & kRandoSeedMask;
    if (!c.options) return bad_code();
    return c;
}

uint64_t RandoRng::next() {   // SplitMix64
    uint64_t z = (s_ += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

uint32_t RandoRng::below(uint32_t n) {
    const uint64_t limit = (0ull - n) % n;   // the first values would be drawn once more often than the others
    for (;;) {
        const uint64_t r = next();
        if (r >= limit) return uint32_t(r % n);
    }
}

std::string rando_stage(const std::string& map) {
    if (map.size() < 6 || map[0] != 'm') return {};
    const int world = (map[1] - '0') * 10 + (map[2] - '0'), part = (map[4] - '0') * 10 + (map[5] - '0');
    switch (world) {
    case 1: return "Nexus";
    case 2: return "1-" + std::to_string(part + 1);
    case 6: return "2-" + std::to_string(part + 1);
    case 4: return "3-" + std::to_string(part + 1);
    case 3: return "4-" + std::to_string(part);   // m03_00 holds no treasure: 4-1 is m03_01
    case 5: return "5-" + std::to_string(part + 1);
    default: return {};
    }
}

namespace {

// The boss rewards a script hands out when a boss dies (docs/item-randomizer.md): the lot ids, sorted.
const int kBossLots[] = {10101, 10110, 10111, 10112, 10230, 10231, 10232, 10450, 10451, 10452, 10550, 10551, 10552, 10630, 10631, 10632};
// Weapons the game or a quest depends on (Demonbrandt, Storm Ruler, Makoto, Soulbrandt): the lots that hand them out.
const int kKeptWeaponLots[] = {10104, 10217, 10234, 10730};
constexpr int32_t kWeapon = 0, kArmour = 0x10000000, kRing = 0x20000000, kGoods = 0x40000000;

bool active(const RandoSlot& s) { return s.weight > 0 && s.item.category >= 0 && s.item.id > 0; }

struct Rules {
    std::set<int> kept_weapons;
    const RandoGame& g;
    explicit Rules(const RandoGame& game) : g(game) {
        for (const int lot : kKeptWeaponLots)
            if (auto it = g.lots.find(lot); it != g.lots.end())
                for (const RandoSlot& s : it->second.slot)
                    if (active(s) && s.item.category == kWeapon) kept_weapons.insert(s.item.id);
    }
    bool key(const RandoItem& i) const {
        if (i.category != kGoods) return false;
        const auto t = g.goods_type.find(i.id);
        return t != g.goods_type.end() && t->second == 1;
    }
    /// An item that never moves (a key moves only through the key step).
    bool kept(int32_t category, int32_t id) const {
        if (category == kWeapon) return kept_weapons.count(id) != 0;
        if (category == kArmour || category == kRing) return false;
        if (category != kGoods) return true;
        const auto t = g.goods_type.find(id);
        if (t == g.goods_type.end()) return true;
        if (t->second == 1 || t->second == 3) return true;          // keys, boss souls
        return id == 37 || id == 38 || id == 1033 || id >= 9995;    // quest items, the Nexial Binding, the eye stones
    }
    bool movable(const RandoSlot& s) const { return active(s) && !kept(s.item.category, s.item.id); }
};

std::set<int> treasure_lots(const RandoGame& g) {
    std::set<int> out;
    for (const RandoSpot& s : g.spots) out.insert(s.lots.begin(), s.lots.end());
    return out;
}

using SlotRef = std::pair<int, int>;

RandoItem at(const RandoGame& g, const RandoLayout& l, const SlotRef& r) {
    const auto it = l.lots.find(r);
    return it != l.lots.end() ? it->second : g.lots.at(r.first).slot[r.second].item;
}

// Fisher-Yates over the items now in `slots`.
void shuffle_slots(const RandoGame& g, RandoLayout& l, const std::vector<SlotRef>& slots, RandoRng rng) {
    std::vector<RandoItem> items;
    for (const SlotRef& r : slots) items.push_back(at(g, l, r));
    for (size_t i = items.size(); i > 1; --i) std::swap(items[i - 1], items[rng.below(uint32_t(i))]);
    for (size_t i = 0; i < slots.size(); ++i) {
        if (items[i] == g.lots.at(slots[i].first).slot[slots[i].second].item) l.lots.erase(slots[i]);
        else l.lots[slots[i]] = items[i];
    }
}

std::vector<SlotRef> pool(const RandoGame& g, const RandoLayout& l, const std::set<int>& lots, const Rules& rules) {
    std::vector<SlotRef> out;
    for (const int id : lots) {
        const auto it = g.lots.find(id);
        if (it == g.lots.end()) continue;
        for (int k = 0; k < 8; ++k) {
            if (!active(it->second.slot[k])) continue;
            const RandoItem now = at(g, l, {id, k});
            if (!rules.kept(now.category, now.id)) out.push_back({id, k});
        }
    }
    return out;
}

std::vector<SlotRef> boss_slots(const RandoGame& g) {
    std::vector<SlotRef> out;
    for (const int id : kBossLots) {
        const auto it = g.lots.find(id);
        if (it == g.lots.end()) continue;
        for (int k = 0; k < 8; ++k)
            if (active(it->second.slot[k])) {
                out.push_back({id, k});
                break;
            }
    }
    return out;
}

constexpr int kFirstClass = 1000, kLastClass = 1009;

int weapon_group(int category) {
    if (category >= 0 && category <= 7) return 1;   // melee
    if (category == 9) return 1;
    if (category == 10) return 2;                   // bows
    if (category == 11) return 3;                   // crossbows
    if (category == 12) return 4;                   // shields
    return 0;                                       // catalysts, talismans, ammunition: left as they are
}

void shuffle_start(const RandoGame& g, RandoLayout& l, const Rules& rules, RandoRng rng) {
    // weapons the player can meet in the game anyway, not upgraded ones (their ids end in 00)
    std::set<int> seen;
    for (const auto& [id, lot] : g.lots)
        for (const RandoSlot& s : lot.slot)
            if (active(s) && s.item.category == kWeapon) seen.insert(s.item.id);
    for (const auto& [id, r] : g.shops)
        if (r.item.type == 0) seen.insert(r.item.id);
    std::set<int> armour[4];
    for (const auto& [id, c] : g.classes) {
        for (int f = 0; f < 4; ++f)
            if (c.equip[f] > 0) seen.insert(c.equip[f]);
        for (int f = 4; f < 8; ++f)
            if (c.equip[f] > 0 && !g.no_armor.count(c.equip[f])) armour[f - 4].insert(c.equip[f]);
    }
    for (const auto& [id, c] : g.classes) {   // std::map: class 1000 first
        for (int f = 0; f < kRandoClassFields; ++f) {
            if (c.equip[f] <= 0 || g.no_armor.count(c.equip[f])) continue;   // nothing there stays nothing
            std::vector<int> pick;
            if (f >= 4) {
                pick.assign(armour[f - 4].begin(), armour[f - 4].end());
            } else {
                const auto own = g.weapons.find(c.equip[f]);
                const int group = own == g.weapons.end() ? 0 : weapon_group(own->second.category);
                if (!group) continue;
                for (const int w : seen) {
                    const auto it = g.weapons.find(w);
                    if (it == g.weapons.end() || w % 100 != 0 || rules.kept_weapons.count(w) || weapon_group(it->second.category) != group) continue;
                    bool can = true;
                    for (int s = 0; s < 4; ++s) can = can && it->second.need[s] <= c.stats[s];
                    if (can) pick.push_back(w);
                }
            }
            if (pick.empty()) continue;
            const int now = pick[rng.below(uint32_t(pick.size()))];
            if (now != c.equip[f]) l.classes[{id, f}] = now;
        }
    }
}

}  // namespace

std::vector<std::pair<int, int>> rando_movable_keys(const RandoGame& g) {
    const Rules rules(g);
    std::set<int> from;
    for (const RandoSpot& s : g.spots)
        if (s.flag >= 0) from.insert(s.lots.begin(), s.lots.end());
    std::vector<SlotRef> out;
    for (const int id : from)
        if (auto it = g.lots.find(id); it != g.lots.end())
            for (int k = 0; k < 8; ++k)
                if (active(it->second.slot[k]) && rules.key(it->second.slot[k].item)) out.push_back({id, k});
    return out;
}

std::vector<std::pair<int, int>> rando_key_targets(const RandoGame& g) {
    const Rules rules(g);
    std::map<int, int> used;   // lot -> how many treasures hand it out
    for (const RandoSpot& s : g.spots)
        for (const int lot : s.lots) ++used[lot];
    std::set<SlotRef> out;
    for (const RandoSpot& s : g.spots) {
        // only 2-1 and 5-1: open as soon as 1-1 is beaten, in worlds whose scripts never ask for a key
        if (s.map != "m06_00_00_00" && s.map != "m05_00_00_00") continue;
        if (g.key_worlds.count(s.map.substr(0, 3)) || s.flag < 0 || s.conditional || s.lots.size() != 1) continue;
        const int id = s.lots.front();
        const auto it = g.lots.find(id);
        if (it == g.lots.end() || used[id] != 1 || it->second.event_id > 0) continue;
        int found = -1, weighted = 0;
        for (int k = 0; k < 8; ++k) {
            const RandoSlot& sl = it->second.slot[k];
            if (sl.weight > 0 || sl.tendency) ++weighted;
            if (rules.movable(sl) && !sl.tendency) found = k;
        }
        if (found >= 0 && weighted == 1) out.insert({id, found});   // the one thing there, every time
    }
    return {out.begin(), out.end()};
}

Status rando_verify(const RandoGame& g, const RandoLayout& l) {
    const Rules rules(g);
    auto fail = [](const std::string& why) { return Status(make_error(ErrorCode::Internal, "randomizer", "The shuffled layout did not pass the check: " + why + ".", "Try another code.")); };
    std::vector<RandoItem> before, after;
    for (const auto& [ref, item] : l.lots) {
        const auto it = g.lots.find(ref.first);
        if (it == g.lots.end() || ref.second < 0 || ref.second > 7 || !active(it->second.slot[ref.second])) return fail("it writes where there was no item");
        const RandoItem& was = it->second.slot[ref.second].item;
        if (rules.kept(was.category, was.id) && !rules.key(was) && was.category != kGoods) return fail("an item that must stay was replaced");
        if (rules.kept(was.category, was.id) && was.category == kGoods && !rules.key(was) && g.goods_type.count(was.id) && g.goods_type.at(was.id) != 3)
            return fail("a quest item was replaced");
        before.push_back(was);
        after.push_back(item);
    }
    std::sort(before.begin(), before.end());
    std::sort(after.begin(), after.end());
    if (before != after) return fail("an item would be lost or doubled");

    const std::vector<SlotRef> targets = rando_key_targets(g);
    const std::vector<SlotRef> keys = rando_movable_keys(g);
    std::set<SlotRef> ok_target(targets.begin(), targets.end()), ok_key(keys.begin(), keys.end());
    // every key in the game: still where it was, or (a key lying in a level) somewhere reachable without any key
    for (const auto& [id, lot] : g.lots)
        for (int k = 0; k < 8; ++k) {
            if (!active(lot.slot[k]) || !rules.key(lot.slot[k].item) || !l.lots.count({id, k})) continue;
            const RandoItem& key = lot.slot[k].item;
            if (!ok_key.count({id, k})) return fail("a key that cannot move was moved");
            bool placed = false;
            for (const auto& [ref, item] : l.lots) placed = placed || (item == key && ok_target.count(ref));
            if (!placed) return fail("a key is not reachable without a key");
        }
    for (const auto& [ref, item] : l.lots)
        if (rules.key(item) && !ok_target.count(ref)) return fail("a key was put where it may not be reachable");
    return ok_status();
}

Result<RandoLayout> rando_generate(const RandoGame& g, const RandoCode& code, const std::function<bool(const RandoLayout&)>& reject) {
    const Rules rules(g);
    const std::set<int> map_lots = treasure_lots(g);
    std::set<int> drop_lots;
    for (const auto& [id, maps] : g.enemy_lots) drop_lots.insert(id);
    Diagnostic last = make_error(ErrorCode::Internal, "randomizer", "No layout passed the check for this code.", "Try another code.");
    for (int attempt = 0; attempt < 32; ++attempt) {
        RandoLayout l;
        l.attempt = attempt;
        // one stream per category, so that turning an option on or off does not reshuffle the others
        auto rng = [&](unsigned category) {
            RandoRng seed((uint64_t(code.seed) << 32) | (uint64_t(category) << 16) | unsigned(attempt));
            return RandoRng(seed.next());
        };
        if (code.options & kRandoKeys) {
            RandoRng r = rng(kRandoKeys);
            std::vector<SlotRef> free = rando_key_targets(g);
            for (const SlotRef& from : rando_movable_keys(g)) {
                if (free.empty()) break;
                const size_t i = r.below(uint32_t(free.size()));
                const SlotRef to = free[i];
                free.erase(free.begin() + static_cast<ptrdiff_t>(i));
                const RandoItem key = g.lots.at(from.first).slot[from.second].item, other = at(g, l, to);
                l.lots[to] = key;
                l.lots[from] = other;
                l.moved_keys.push_back({from, to});
            }
        }
        if (code.options & kRandoMap) shuffle_slots(g, l, pool(g, l, map_lots, rules), rng(kRandoMap));
        if (code.options & kRandoEnemies) shuffle_slots(g, l, pool(g, l, drop_lots, rules), rng(kRandoEnemies));
        if (code.options & kRandoBosses) shuffle_slots(g, l, boss_slots(g), rng(kRandoBosses));
        if (code.options & kRandoShops) {
            RandoRng r = rng(kRandoShops);
            std::vector<int> rows;
            std::vector<RandoShopItem> wares;
            for (const auto& [id, row] : g.shops) {
                const int32_t cat = row.item.type == 0 ? kWeapon : row.item.type == 1 ? kArmour : row.item.type == 2 ? kRing : row.item.type == 3 ? kGoods : -1;
                // shop_type 0: the item merchants; spell and miracle vendors and trades stay as they are
                if (row.shop_type != 0 || row.material >= 0 || cat < 0 || rules.kept(cat, row.item.id)) continue;
                rows.push_back(id);
                wares.push_back(row.item);
            }
            for (size_t i = wares.size(); i > 1; --i) std::swap(wares[i - 1], wares[r.below(uint32_t(i))]);
            for (size_t i = 0; i < rows.size(); ++i)
                if (!(wares[i] == g.shops.at(rows[i]).item)) l.shops[rows[i]] = wares[i];
        }
        if (code.options & kRandoStart) shuffle_start(g, l, rules, rng(kRandoStart));
        const Status st = rando_verify(g, l);
        if (st.ok() && !(reject && reject(l))) return l;
        if (!st.ok()) last = st.error();
    }
    return last;
}

std::vector<RandoSpoiler> rando_spoiler(const RandoGame& g, const RandoLayout& l) {
    const Rules rules(g);
    auto name = [&](int32_t category, int32_t id, uint16_t num) {
        const auto it = g.item_names.find({category, id});
        std::string n = it != g.item_names.end() && !it->second.empty() ? it->second : "#" + std::to_string(id);
        if (num > 1) n += " x" + std::to_string(num);
        return n;
    };
    std::map<int, std::set<std::string>> where;   // lot -> stages
    for (const RandoSpot& s : g.spots)
        for (const int lot : s.lots) where[lot].insert(rando_stage(s.map));
    for (const auto& [lot, maps] : g.enemy_lots)
        for (const std::string& m : maps) where[lot].insert(rando_stage(m));
    const std::set<int> bosses(std::begin(kBossLots), std::end(kBossLots));
    std::vector<RandoSpoiler> out;
    for (const auto& [ref, item] : l.lots) {
        const RandoItem& was = g.lots.at(ref.first).slot[ref.second].item;
        RandoSpoiler s;
        s.kind = rules.key(item) ? "key" : bosses.count(ref.first) ? "boss" : g.enemy_lots.count(ref.first) ? "enemy" : "map";
        s.item = name(item.category, item.id, item.num);
        s.before = name(was.category, was.id, was.num);
        for (const std::string& stage : where[ref.first]) s.where += (s.where.empty() ? "" : ", ") + stage;
        if (s.kind == "enemy" && s.where.empty()) continue;   // a drop no enemy in the levels has
        out.push_back(std::move(s));
    }
    auto ware = [&](const RandoShopItem& w) {
        return name(w.type == 0 ? kWeapon : w.type == 1 ? kArmour : w.type == 2 ? kRing : kGoods, w.id, 1);
    };
    for (const auto& [row, item] : l.shops) {
        RandoSpoiler s;
        s.kind = "shop";
        s.item = ware(item);
        s.before = ware(g.shops.at(row).item);
        s.group = row / 1000;
        out.push_back(std::move(s));
    }
    for (const auto& [ref, id] : l.classes) {
        RandoSpoiler s;
        s.kind = "start";
        const int32_t cat = ref.second < 4 ? kWeapon : kArmour;
        s.item = name(cat, id, 1);
        s.before = name(cat, g.classes.at(ref.first).equip[ref.second], 1);
        s.where = std::to_string(ref.first);
        out.push_back(std::move(s));
    }
    std::stable_sort(out.begin(), out.end(), [](const RandoSpoiler& a, const RandoSpoiler& b) { return a.item < b.item; });
    return out;
}

static_assert(kFirstClass < kLastClass);

}  // namespace desmm
