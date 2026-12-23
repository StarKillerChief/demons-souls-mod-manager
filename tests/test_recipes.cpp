// SPDX-License-Identifier: MIT
// The manager's own mods and the parameter reader (docs/compatibility.md section 14). Made-up tables only.
#include <cstring>

#include "desmm/param.hpp"
#include "desmm/recipes.hpp"
#include "desmm/texmerge.hpp"
#include "helpers.hpp"

using namespace desmm;
using th::Env;
using th::put;

namespace {

std::string be(uint32_t v, int n) {
    std::string s;
    for (int i = n - 1; i >= 0; --i) s.push_back(char(uint8_t(v >> (8 * i))));
    return s;
}
std::string padded(const std::string& s, size_t n) {
    std::string r = s;
    r.resize(n, '\0');
    return r;
}

struct F {
    const char* type;
    const char* name;
};

std::string paramdef(const std::string& type, const std::vector<F>& fields) {
    std::string out = be(0, 4) + be(0x30, 2) + be(1, 2) + be(uint32_t(fields.size()), 2) + be(0xAC, 2) + padded(type, 0x20);
    out = padded(out, 0x30);
    for (const F& f : fields) {
        std::string e = padded("", 0x40) + padded(f.type, 8);
        e = padded(e, 0x64);
        e += be(4, 4);
        e = padded(e, 0x8C) + padded(f.name, 0x20);
        out += padded(e, 0xAC);
    }
    return out;
}

std::string param(const std::string& type, size_t row_size, const std::vector<std::pair<uint32_t, std::string>>& rows) {
    std::string head = padded(be(0, 4) + be(0, 2) + be(0, 2) + be(1, 2) + be(uint32_t(rows.size()), 2) + type, 0x30);
    std::string table, data;
    const size_t at = 0x30 + rows.size() * 12;
    for (const auto& [id, row] : rows) {
        table += be(id, 4) + be(uint32_t(at + data.size()), 4) + be(0, 4);
        data += padded(row, row_size);
    }
    return head + table + data;
}

std::string bnd3(const std::vector<std::pair<std::string, std::string>>& files) {
    const size_t names_at = 0x20 + files.size() * 0x18;
    std::string names;
    std::vector<size_t> name_off;
    for (const auto& [n, d] : files) {
        name_off.push_back(names_at + names.size());
        names += "N:\\x\\" + n + std::string(1, '\0');
    }
    std::string table, data;
    const size_t data_at = names_at + names.size();
    for (size_t i = 0; i < files.size(); ++i) {
        table += be(0x40000000, 4) + be(uint32_t(files[i].second.size()), 4) + be(uint32_t(data_at + data.size()), 4) + be(uint32_t(i), 4) + be(uint32_t(name_off[i]), 4) +
                 be(uint32_t(files[i].second.size()), 4);
        data += files[i].second;
    }
    return padded("BND307D7R6", 0x10) + be(uint32_t(files.size()), 4) + padded("", 0x0C) + table + names + data;
}

std::string f32(float v) {
    uint32_t u = 0;
    std::memcpy(&u, &v, 4);
    return be(u, 4);
}

// goods: s32 goodsType; u8 a:3, b:5; f32 weight
std::string goods_def() { return paramdef("GOODS_ST", {{"s32", "goodsType"}, {"u8", "a:3"}, {"u8", "b:5"}, {"f32", "weight"}}); }
std::string goods_row(uint32_t kind, float weight) { return be(kind, 4) + std::string(1, '\x2a') + f32(weight); }
std::string goods_param() { return param("GOODS_ST", 9, {{1000, goods_row(0, 1.5f)}, {1001, goods_row(1, 2.0f)}, {1002, goods_row(0, 0.0f)}}); }

}  // namespace

TEST(recipes_param_values_are_read_and_changed_in_place) {
    const std::string bnd = bnd3({{"EquipParamGoods.param", goods_param()}});
    auto set = ParamSet::open(bnd, bnd3({{"goods.paramdef", goods_def()}}));
    CHECK_OK(set);
    CHECK_EQ(set->rows("EquipParamGoods").size(), size_t(3));
    int64_t v = 0;
    CHECK(set->get("EquipParamGoods", 1001, "goodsType", v));
    CHECK_EQ(v, int64_t(1));
    CHECK(set->get("EquipParamGoods", 1000, "a", v));
    CHECK_EQ(v, int64_t(2));
    CHECK(set->get("EquipParamGoods", 1000, "b", v));
    CHECK_EQ(v, int64_t(5));
    CHECK(!set->get("EquipParamGoods", 9999, "goodsType", v));
    float w = 0;
    CHECK(set->get_float("EquipParamGoods", 1000, "weight", w));
    CHECK_EQ(w, 1.5f);
    CHECK(set->set_float("EquipParamGoods", 1000, "weight", 0.0f));
    CHECK_EQ(set->changed(), size_t(1));
    CHECK_EQ(set->bytes().size(), bnd.size());
    size_t differs = 0;
    for (size_t i = 0; i < bnd.size(); ++i) differs += bnd[i] != set->bytes()[i];
    CHECK(differs >= 1 && differs <= 4);
}

TEST(recipes_weightless_consumables_is_built_from_the_players_tables) {
    th::TempDir g;
    const fs::path usr = g.path() / "USRDIR";
    put(usr, "paramdef/paramdef.paramdefbnd.dcx", dcx_encode_edge(bnd3({{"goods.paramdef", goods_def()}})));
    put(usr, "param/gameparam/gameparamna.parambnd.dcx", dcx_encode_edge(bnd3({{"EquipParamGoods.param", goods_param()}})));
    const fs::path out = g.path() / "out";
    auto r = build_recipe("weightless_consumables", usr, out);
    CHECK_OK(r);
    CHECK_EQ(r->files, size_t(1));
    CHECK_EQ(r->values, size_t(1));
    auto plain = dcx_decode(th::read_file(out / "param/gameparam/gameparamna.parambnd.dcx"));
    CHECK_OK(plain);
    auto set = ParamSet::open(plain.value(), bnd3({{"goods.paramdef", goods_def()}}));
    CHECK_OK(set);
    float w = 1;
    CHECK(set->get_float("EquipParamGoods", 1000, "weight", w));
    CHECK_EQ(w, 0.0f);
    CHECK(set->get_float("EquipParamGoods", 1001, "weight", w));
    CHECK_EQ(w, 2.0f);   // not a consumable
    CHECK(th::read_file(out / "BUILT-LOCALLY.txt").find("recipe: weightless_consumables") != std::string::npos);

    // tables that are not the expected ones: refused, nothing written
    auto bad = build_recipe("old_monk_drop", usr, g.path() / "none");
    CHECK(!bad.ok());
    CHECK(!fs::exists(g.path() / "none"));
    CHECK(!build_recipe("no_such_recipe", usr, g.path() / "none").ok());
}

TEST(recipes_every_recipe_has_both_languages) {
    for (const Recipe& r : recipes()) {
        CHECK(!r.name.empty() && !r.name_pt.empty() && !r.summary.empty() && !r.summary_pt.empty());
        CHECK(find_recipe(r.id) == &r);
        CHECK(r.summary_pt.find("gameplay") == std::string::npos);
    }
}
