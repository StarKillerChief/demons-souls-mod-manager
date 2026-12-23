// SPDX-License-Identifier: MIT
// Item Randomizer: moves the game's items around, building an ordinary mod from the player's own game files.
// Evidence for every rule about the game's data is in docs/item-randomizer.md.
//
// The same code and the same game files give byte-identical output on any PC: the random numbers are our own
// (SplitMix64 with rejection sampling), everything is walked in ID order, and no std:: shuffle or distribution is used.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "desmm/error.hpp"

namespace desmm {

/// The mod's folder, and the id it travels with in a collection.
inline constexpr const char* kRandomizerModName = "Item Randomizer";
inline constexpr const char* kRandomizerId = "item-randomizer";
/// A file at the top of the built folder: the code it was built from. It marks the folder as ours.
inline constexpr const char* kRandomizerMarker = "desmm-randomizer.json";
/// The only file the randomizer changes (below USRDIR).
inline constexpr const char* kRandomizerParamFile = "param/gameparam/gameparamna.parambnd.dcx";
/// The only game release whose item data the randomizer was written against.
inline constexpr const char* kRandomizerTitleId = "BLUS30443";

enum RandoOption : unsigned {
    kRandoMap = 1,        // treasure lying in the levels
    kRandoEnemies = 2,    // what common enemies drop
    kRandoBosses = 4,     // the boss rewards
    kRandoShops = 8,      // what merchants sell (not the spell and miracle vendors)
    kRandoKeys = 16,      // keys that lie in the levels
    kRandoStart = 32,     // the starting equipment of the ten classes
};
inline constexpr unsigned kRandoAll = 63;
inline constexpr unsigned kRandoLight = kRandoMap | kRandoEnemies | kRandoBosses | kRandoShops;

struct RandoCode {
    unsigned options = kRandoLight;
    uint32_t seed = 0;   // 20 bits
};
inline constexpr uint32_t kRandoSeedMask = (1u << 20) - 1;

/// "K7M2-QX4D": format version, options, seed and a 10-bit checksum in 8 Crockford base32 characters.
std::string rando_code_text(const RandoCode& code);
/// Reads a code however it was typed (case, spaces, dashes, O for 0, I or L for 1). InvalidArgument for a typo.
Result<RandoCode> rando_code_parse(const std::string& text);

/// The randomizer's own random numbers.
class RandoRng {
public:
    explicit RandoRng(uint64_t seed) : s_(seed) {}
    uint64_t next();
    uint32_t below(uint32_t n);   // 0 .. n-1, without bias; n > 0

private:
    uint64_t s_;
};

// --- the game's data, as much of it as the randomizer needs ----------------------------------------------------------

struct RandoItem {
    int32_t category = -1;   // 0 weapon, 0x10000000 armour, 0x20000000 ring, 0x40000000 goods; -1 nothing
    int32_t id = 0;
    uint16_t num = 0;
    bool operator==(const RandoItem& o) const { return category == o.category && id == o.id && num == o.num; }
    bool operator<(const RandoItem& o) const { return category != o.category ? category < o.category : id != o.id ? id < o.id : num < o.num; }
};

struct RandoSlot {
    RandoItem item;
    uint16_t weight = 0;
    bool tendency = false;   // its chance depends on world tendency
};

struct RandoLot {
    std::vector<size_t> rows;   // offsets of the row (every row with this id) in the parameter archive
    RandoSlot slot[8];
    int32_t event_id = 0;       // a one-time drop's flag
};

struct RandoShopItem {
    int32_t type = 0, id = 0, price = 0;   // equipType 0 weapon, 1 armour, 2 ring, 3 goods
    bool operator==(const RandoShopItem& o) const { return type == o.type && id == o.id && price == o.price; }
};
struct RandoShopRow {
    size_t row = 0;
    uint8_t shop_type = 0;
    RandoShopItem item;
    int32_t material = -1;
};

inline constexpr int kRandoClassFields = 8;   // right, spare right, left, spare left, helm, chest, hands, legs
struct RandoClassRow {
    size_t row = 0;
    int stats[4] = {};   // strength, dexterity, magic, faith
    int32_t equip[kRandoClassFields] = {};
};

struct RandoWeapon {
    int category = 0;
    int need[4] = {};   // strength, dexterity, magic, faith
};

struct RandoSpot {          // one treasure in a map
    std::string map;        // "m06_00_00_00"
    std::vector<int> lots;
    int flag = -1;          // the object's entity id: the game's "already taken" flag
    bool conditional = false;   // a script turns it on or off
};

struct RandoGame {
    std::string archive;    // the parameter archive, unpacked
    std::map<int, RandoLot> lots;
    std::map<int, RandoShopRow> shops;
    std::map<int, RandoClassRow> classes;   // only the ten starting classes
    std::map<int, RandoWeapon> weapons;
    std::map<int, int> goods_type;
    std::set<int> no_armor;   // the "nothing worn" entries of the armour table (they have no model)
    std::vector<RandoSpot> spots;
    std::map<int, std::set<std::string>> enemy_lots;   // drop lot -> maps where an enemy with it stands
    std::set<std::string> key_worlds;                  // "m04": worlds whose scripts check for a key
    std::map<std::pair<int, int>, std::string> item_names;   // (category, id) -> the game's English name
};

/// Reads the player's game. GameFilesMissing when the folder or a file is missing, Unsupported for another release.
Result<RandoGame> load_rando_game(const std::filesystem::path& usrdir);

struct RandoLayout {
    std::map<std::pair<int, int>, RandoItem> lots;              // (lot, slot) -> new item
    std::map<int, RandoShopItem> shops;                         // shop row -> new ware
    std::map<std::pair<int, int>, int32_t> classes;             // (class, field) -> new equipment
    std::vector<std::pair<std::pair<int, int>, std::pair<int, int>>> moved_keys;   // from (lot, slot) to (lot, slot)
    int attempt = 0;
};

/// The stage a map is, as players call it: "1-1" ... "5-3", "Nexus".
std::string rando_stage(const std::string& map);
/// Key items that lie in the levels and may move: (lot, slot), in order.
std::vector<std::pair<int, int>> rando_movable_keys(const RandoGame& game);
/// Where a key item may move to: a treasure the game can hand out as soon as 1-1 is beaten, with no key, always.
std::vector<std::pair<int, int>> rando_key_targets(const RandoGame& game);

/// Checks that a layout cannot make the game impossible to finish, and that nothing was lost or doubled.
Status rando_verify(const RandoGame& game, const RandoLayout& layout);

/// The layout of a code. A layout that fails rando_verify (or `reject`, a test seam) is rolled again, the same way everywhere.
Result<RandoLayout> rando_generate(const RandoGame& game, const RandoCode& code, const std::function<bool(const RandoLayout&)>& reject = {});

/// The unpacked archive with the layout written into it (nothing else changes).
std::string rando_apply(const RandoGame& game, const RandoLayout& layout);

/// Builds the mod folder: <out>/param/gameparam/gameparamna.parambnd.dcx, the marker and a note.
Status rando_write_mod(const RandoGame& game, const RandoCode& code, const RandoLayout& layout, const std::filesystem::path& out);

/// The code a built folder was made from; NotFound when the folder is not the randomizer's.
Result<RandoCode> rando_read_marker(const std::filesystem::path& folder);

/// How many item, shop and starting-equipment rows of `other` (a parameter archive file) both differ from the game's
/// and are rows the layout changes. `touches` counts all of its changed rows in those three tables.
struct RandoOverlap {
    size_t rows = 0;
    size_t touches = 0;
};
Result<RandoOverlap> rando_overlap(const RandoGame& game, const RandoLayout& layout, const std::string& other_file_bytes);

// --- the spoiler list --------------------------------------------------------------------------------------------------

struct RandoSpoiler {
    std::string kind;       // "key" | "map" | "enemy" | "boss" | "shop" | "start"
    std::string item;       // what is there now
    std::string before;     // what was there in the original game
    std::string where;      // "1-1", "1-1, 1-2", "Nexus"; for "start" the class number "1000"
    int group = 0;          // shop rows: the merchant (row id / 1000)
};
std::vector<RandoSpoiler> rando_spoiler(const RandoGame& game, const RandoLayout& layout);

}  // namespace desmm
