// SPDX-License-Identifier: MIT
#include "desmm/recipes.hpp"

#include <functional>

#include "desmm/despatcher.hpp"
#include "desmm/param.hpp"
#include "desmm/texmerge.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {
namespace {

constexpr uint64_t kMaxParamFile = 64ull << 20;
// ItemLotParam's lotItemCategory values (paramdef/itemlot_itemcategory.tdf)
constexpr int64_t kNothing = -1, kGoods = 1073741824, kArmour = 268435456;
// EquipParamGoods' goodsType (equipparam_goodstype.tdf) and EquipParamWeapon's weaponCategory (equipparam_weaponcategory.tdf)
constexpr int64_t kConsumable = 0, kMaterial = 2, kArrow = 13, kBolt = 14;

struct Log {
    std::string lines;
    void add(const std::string& s) { lines += "change: " + s + "\n"; }
};

bool is(const ParamSet& p, const char* param, uint32_t row, const char* field, int64_t a, int64_t b) {
    int64_t v = 0;
    return p.get(param, row, field, v) && (v == a || v == b);
}

// NpcParam 99 is the black phantom the Old Monk fight summons when no player does; ItemLotParam 16581 is the game's own
// lot of the head wrappings (EquipParamProtector 180000) for that phantom. dropType 1 is "a dropped item".
bool old_monk_drop(ParamSet& p, Log& log) {
    constexpr uint32_t npc = 99, lot = 16581;
    if (!is(p, "NpcParam", npc, "dropType", 0, 1) || !is(p, "NpcParam", npc, "itemLotId_1", -1, lot)) return false;
    int64_t points = 0;
    if (!is(p, "ItemLotParam", lot, "lotItemCategory01", kArmour, kArmour) || !is(p, "ItemLotParam", lot, "lotItemId01", 180000, 180000) ||
        !p.get("ItemLotParam", lot, "lotItemBasePoint01", points) || points <= 0)
        return false;
    p.set("NpcParam", npc, "dropType", 1);
    p.set("NpcParam", npc, "itemLotId_1", lot);
    log.add("NpcParam 99: dropType = 1, itemLotId_1 = 16581");
    return true;
}

// ItemLotParam 10950 is the lot of the ore demon (NpcParam 511000 to 511004): nothing 100 points, the soul (goods 34) 1000.
bool primeval_demon_soul(ParamSet& p, Log& log) {
    constexpr uint32_t lot = 10950;
    if (!is(p, "ItemLotParam", lot, "lotItemCategory01", kNothing, kNothing) || !is(p, "ItemLotParam", lot, "lotItemBasePoint01", 100, 0) ||
        !is(p, "ItemLotParam", lot, "lotItemCategory02", kGoods, kGoods) || !is(p, "ItemLotParam", lot, "lotItemId02", 34, 34) ||
        !is(p, "ItemLotParam", lot, "lotItemBasePoint02", 1000, 1000))
        return false;
    p.set("ItemLotParam", lot, "lotItemBasePoint01", 0);
    log.add("ItemLotParam 10950: lotItemBasePoint01 = 0 (was 100 points of nothing against 1000 of the soul)");
    return true;
}

bool zero_weights(ParamSet& p, Log& log, const char* param, const char* kind_field, int64_t a, int64_t b) {
    if (!p.has_field(param, "weight") || !p.has_field(param, kind_field)) return false;
    size_t n = 0;
    for (const uint32_t row : p.rows(param)) {
        float w = 0;
        if (!is(p, param, row, kind_field, a, b) || !p.get_float(param, row, "weight", w) || !(w > 0)) continue;
        p.set_float(param, row, "weight", 0.0f);
        ++n;
    }
    if (n) log.add(std::string(param) + ": weight = 0 in " + std::to_string(n) + " rows with " + kind_field + " " + std::to_string(a) + (b == a ? "" : " or " + std::to_string(b)));
    return n != 0;
}

const std::map<std::string, std::function<bool(ParamSet&, Log&)>>& edits() {
    static const std::map<std::string, std::function<bool(ParamSet&, Log&)>> e = {
        {"old_monk_drop", old_monk_drop},
        {"primeval_demon_soul", primeval_demon_soul},
        {"weightless_consumables", [](ParamSet& p, Log& l) { return zero_weights(p, l, "EquipParamGoods", "goodsType", kConsumable, kConsumable); }},
        {"weightless_materials", [](ParamSet& p, Log& l) { return zero_weights(p, l, "EquipParamGoods", "goodsType", kMaterial, kMaterial); }},
        {"weightless_ammo", [](ParamSet& p, Log& l) { return zero_weights(p, l, "EquipParamWeapon", "weaponCategory", kArrow, kBolt); }},
    };
    return e;
}

}  // namespace

const std::vector<Recipe>& recipes() {
    static const std::vector<Recipe> r = {
        {"old_monk_drop", "Old Monk drop offline", "Item do Velho Monge offline",
         "The black phantom of the Old Monk fight drops the Monk's head armour, which otherwise needs online play.",
         "O fantasma negro da luta do Velho Monge deixa a armadura de cabe\xC3\xA7" "a do monge, que sem isso s\xC3\xB3 se consegue online.",
         "RaptorMelonMods (Offline Monks Head Collar and Head Wrappings)", 200},
        {"primeval_demon_soul", "Primeval Demon always drops its soul", "Dem\xC3\xB4nio Primordial sempre solta a alma",
         "The Primeval Demon no longer has a chance of dropping nothing.", "O Dem\xC3\xB4nio Primordial deixa de ter chance de n\xC3\xA3o soltar nada.",
         "SkullFire58 (Primeval Demon - Pantheon Door - Monk's Head Wrappings Tweaks)", 134},
        {"weightless_consumables", "Weightless consumables", "Consum\xC3\xADveis sem peso", "Consumable items weigh nothing.", "Itens consum\xC3\xADveis n\xC3\xA3o pesam nada.",
         "MarkusOfLondor (Consumables Weight Nothing)", 137},
        {"weightless_materials", "Weightless upgrade materials", "Materiais de melhoria sem peso", "Upgrade materials weigh nothing.", "Materiais de melhoria n\xC3\xA3o pesam nada.",
         "Scholeric (Weightless Upgrade Materials)", 153},
        {"weightless_ammo", "Weightless arrows and bolts", "Flechas e virotes sem peso", "Arrows and bolts weigh nothing.", "Flechas e virotes n\xC3\xA3o pesam nada.", "", 0},
    };
    return r;
}

const Recipe* find_recipe(const std::string& id) {
    for (const Recipe& r : recipes())
        if (r.id == id) return &r;
    return nullptr;
}

Result<RecipeResult> build_recipe(const std::string& id, const fs::path& usr, const fs::path& out, const OpContext& ctx) {
    const Recipe* recipe = find_recipe(id);
    const auto edit = edits().find(id);
    if (!recipe || edit == edits().end()) return make_error(ErrorCode::InvalidArgument, id, "There is no recipe with that name.", "See: desmm recipes.");
    std::error_code ec;
    if (usr.empty() || !fs::is_directory(usr, ec))
        return make_error(ErrorCode::GameFilesMissing, recipe->name, "This mod is built from your own copy of the game, and the manager does not know where it is yet.",
                          "Open Soulbrandt once and finish its setup (it asks for the game folder), then try again.");
    auto missing = [&](const std::string& rel) {
        return make_error(ErrorCode::ConvertMismatch, rel, "Your copy of the game does not have the values this mod changes (another version of the game).", "Nothing was installed.");
    };
    auto read_plain = [&](const std::string& rel) -> Result<std::string> {
        auto b = read_text_file(usr / path_from_utf8(rel), kMaxParamFile);
        if (!b.ok()) return b.error();
        return dcx_decode(b.value());
    };
    auto defs = read_plain("paramdef/paramdef.paramdefbnd.dcx");
    if (!defs.ok()) return missing("paramdef/paramdef.paramdefbnd.dcx");
    RecipeResult result;
    std::string notes;
    // the US and European discs' program loads gameparamna, the Japanese and Asian ones gameparam (Soulbrandt docs/132)
    const char* const files[] = {"param/gameparam/gameparamna.parambnd.dcx", "param/gameparam/gameparam.parambnd.dcx"};
    size_t done = 0;
    for (const char* rel : files) {
        if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, recipe->name, "The build was cancelled.");
        ctx.report_step("convert", 0, 100, done++, 2, rel);
        if (!fs::is_regular_file(usr / path_from_utf8(rel), ec)) continue;
        auto plain = read_plain(rel);
        if (!plain.ok()) return missing(rel);
        auto set = ParamSet::open(std::move(plain.value()), defs.value());
        if (!set.ok()) return set.error();
        Log log;
        if (!edit->second(set.value(), log) || !set->changed()) {
            if (result.files == 0 && std::string(rel) == files[0]) return missing(rel);   // the file the game reads must take it
            notes += std::string("not_changed: ") + rel + "\n";
            continue;
        }
        const fs::path dest = out / path_from_utf8(rel);
        fs::create_directories(dest.parent_path(), ec);
        if (auto st = write_file_atomic(dest, dcx_encode_edge(set->bytes())); !st.ok()) return st.error();
        if (!result.files) result.values = set->changed();
        ++result.files;
        notes += std::string("file: ") + rel + "\n" + log.lines;
    }
    if (!result.files) return missing(files[0]);
    ctx.report_step("convert", 0, 100, 2, 2, "");
    const std::string note = "This mod was made on this PC by the Demon's Souls Mod Manager from your own copy of the game.\n"
                             "Do not share this folder (it contains parts of the game).\n\nbuilt_locally: yes\nrecipe: " +
                             id + "\nmod: " + recipe->name + "\n" + (recipe->credit.empty() ? std::string() : "idea: " + recipe->credit + "\n") + notes;
    if (auto st = write_file_atomic(out / kBuiltLocallyNote, note); !st.ok()) return st.error();
    return result;
}

}  // namespace desmm
