// SPDX-License-Identifier: MIT
// Texture packs (TPF in DCX): reading, writing, combining the changes of several mods; and the manager's plan and its
// "Merged textures" mod. Synthetic packs only: no game data.
#include "helpers.hpp"
#include "miniz.h"
#include "desmm/merge.hpp"
#include "desmm/texmerge.hpp"

using namespace desmm;
using th::Env;
using th::put;

namespace {

void be32(std::string& d, size_t o, uint32_t v) {
    d[o] = char(v >> 24);
    d[o + 1] = char(v >> 16);
    d[o + 2] = char(v >> 8);
    d[o + 3] = char(v);
}

// A TPF the way the game's file is laid out: header, 32-byte entries, names, data from a 256-byte boundary.
struct Tex { std::string name, data; int fmt = 5; };
std::string make_tpf(const std::vector<Tex>& texs) {
    TpfFile f;
    f.header = std::string("TPF\0", 4) + std::string(12, '\0');
    f.header[11] = 0;
    for (const Tex& t : texs) {
        TpfTexture x;
        x.name = t.name;
        x.entry = std::string(32, '\0');
        x.entry[8] = char(t.fmt);
        x.entry[13] = 4;   // width 4
        x.entry[15] = 4;   // height 4
        x.data = t.data;
        f.textures.push_back(x);
    }
    return tpf_write(f);
}
std::string pad16(std::string s) {
    s.resize((s.size() + 15) / 16 * 16, 'x');
    return s;
}
std::string tex_data(const std::string& tag, size_t n = 64) { return pad16(std::string(n, tag.empty() ? 'a' : tag[0])); }

// DFLT DCX, as other tools write it.
std::string make_dflt(const std::string& plain) {
    size_t clen = 0;
    void* z = tdefl_compress_mem_to_heap(plain.data(), plain.size(), &clen, TDEFL_WRITE_ZLIB_HEADER | 128);
    std::string c(static_cast<char*>(z), clen);
    mz_free(z);
    std::string h("DCX\0", 4);
    h.resize(0x4C, '\0');
    be32(h, 4, 0x10000); be32(h, 8, 0x18); be32(h, 12, 0x24); be32(h, 16, 0x24); be32(h, 20, 0x2C);
    std::memcpy(&h[0x18], "DCS\0", 4);
    be32(h, 0x1C, uint32_t(plain.size()));
    be32(h, 0x20, uint32_t(c.size()));
    std::memcpy(&h[0x24], "DCP\0", 4);
    std::memcpy(&h[0x28], "DFLT", 4);
    std::memcpy(&h[0x44], "DCA\0", 4);
    be32(h, 0x48, 8);
    return h + c;
}

std::vector<std::string> names(const TpfFile& f) {
    std::vector<std::string> v;
    for (const auto& t : f.textures) v.push_back(t.name);
    return v;
}

const std::vector<Tex> kDisc = {{"Icon", tex_data("i")}, {"Title", tex_data("t", 128)}, {"Menu14", tex_data("m")}, {"Logo_03", tex_data("l", 128)}};

}  // namespace

TEST(texmerge_dcx_round_trip_and_both_kinds_are_read) {
    std::string big;
    for (int i = 0; i < 200000; ++i) big.push_back(char((i * 7) % 251));
    const std::string edge = dcx_encode_edge(big);
    CHECK(edge.compare(0, 4, std::string("DCX\0", 4)) == 0);
    auto back = dcx_decode(edge);
    CHECK_OK(back);
    CHECK(back.value() == big);
    auto dflt = dcx_decode(make_dflt(big));
    CHECK_OK(dflt);
    CHECK(dflt.value() == big);
    // empty and tiny data, and plain bytes pass through
    CHECK(dcx_decode(dcx_encode_edge("")).value().empty());
    CHECK_EQ(dcx_decode(dcx_encode_edge("abc")).value(), std::string("abc"));
    CHECK_EQ(dcx_decode("plain").value(), std::string("plain"));
    // a cut-short file is an error, not a crash
    CHECK(!dcx_decode(edge.substr(0, edge.size() / 2)).ok());
    CHECK(!dcx_decode(edge.substr(0, 0x30)).ok());
}

TEST(texmerge_tpf_parse_write_keeps_every_texture) {
    const std::string f = make_tpf(kDisc);
    auto t = tpf_parse(f);
    CHECK_OK(t);
    CHECK_EQ(names(t.value()), (std::vector<std::string>{"Icon", "Title", "Menu14", "Logo_03"}));
    CHECK_EQ(t->find("Title")->data, tex_data("t", 128));
    CHECK(tpf_write(t.value()) == f);              // byte for byte
    CHECK(!tpf_parse("TPF").ok());
    CHECK(!tpf_parse(std::string("TPF\0", 4) + std::string(60, '\xff')).ok());
}

TEST(texmerge_two_mods_keep_their_own_textures) {
    auto base = tpf_parse(make_tpf(kDisc)).value();
    auto ptbr = tpf_parse(make_tpf({{"Icon", tex_data("i")}, {"Title", tex_data("t", 128)}, {"Menu14", tex_data("P")}, {"Logo_03", tex_data("l", 128)}})).value();
    auto remaster = tpf_parse(make_tpf({{"Icon", tex_data("i")}, {"Title", tex_data("R", 256)}, {"Menu14", tex_data("m")}, {"Logo_03", tex_data("L", 64)}, {"Logo_04", tex_data("N", 96)}})).value();
    CHECK_EQ(tpf_changed(base, ptbr), (std::vector<std::string>{"Menu14"}));
    CHECK_EQ(tpf_changed(base, remaster), (std::vector<std::string>{"Title", "Logo_03", "Logo_04"}));
    TpfMerge m = tpf_merge(base, {{"PC Remaster", &remaster}, {"PT-BR", &ptbr}});   // lowest first
    CHECK_EQ(names(m.merged), (std::vector<std::string>{"Icon", "Title", "Menu14", "Logo_03", "Logo_04"}));
    CHECK_EQ(m.merged.find("Menu14")->data, tex_data("P"));
    CHECK_EQ(m.merged.find("Title")->data, tex_data("R", 256));
    CHECK_EQ(m.merged.find("Logo_03")->data, tex_data("L", 64));
    CHECK_EQ(m.merged.find("Logo_04")->data, tex_data("N", 96));
    CHECK_EQ(m.given[0].size(), size_t(3));
    CHECK_EQ(m.given[1], (std::vector<std::string>{"Menu14"}));
    CHECK(m.clashes.empty());
    // the file reads back, and a texture the game's file has keeps its place
    auto again = tpf_parse(tpf_write(m.merged));
    CHECK_OK(again);
    CHECK_EQ(names(again.value()), names(m.merged));
}

TEST(texmerge_the_higher_mod_wins_a_texture_both_change) {
    auto base = tpf_parse(make_tpf(kDisc)).value();
    auto a = tpf_parse(make_tpf({{"Icon", tex_data("i")}, {"Title", tex_data("A", 128)}, {"Menu14", tex_data("m")}, {"Logo_03", tex_data("l", 128)}})).value();
    auto b = tpf_parse(make_tpf({{"Icon", tex_data("i")}, {"Title", tex_data("B", 128)}, {"Menu14", tex_data("m")}, {"Logo_03", tex_data("l", 128)}})).value();
    TpfMerge m = tpf_merge(base, {{"low", &a}, {"high", &b}});
    CHECK_EQ(m.merged.find("Title")->data, tex_data("B", 128));
    CHECK_EQ(m.clashes.size(), size_t(1));
    CHECK(m.clashes[0].second == "high");
    CHECK(m.given[0].empty());                          // the lower mod gives nothing now
    CHECK_EQ(m.given[1].size(), size_t(1));
}

namespace {

// disc: menu/menu.tpf.dcx; two mods; PT-BR on top as in the owner's list
struct Rig {
    Env env;
    std::unique_ptr<Manager> mgr;
    Rig() {
        th::put(env.root.path(), "disc/PS3_GAME/PARAM.SFO", "BLUS30443");
        th::put(env.root.path(), "disc/PS3_GAME/USRDIR/font/x.bin");
        th::put(env.root.path(), "disc/PS3_GAME/USRDIR/msg/x.bin");
        const std::string disc = dcx_encode_edge(make_tpf(kDisc));
        th::write_file(env.root.path() / "disc/PS3_GAME/USRDIR/menu/menu.tpf.dcx", disc);
        th::write_file(env.root.path() / "disc/PS3_GAME/USRDIR/param/drawparam/a.parambnd", "plain");
        th::write_file(env.root.path() / "disc/PS3_GAME/USRDIR/param/drawparam/a.parambnd.dcx", "dcx");
        th::write_file(env.root.path() / "disc/PS3_GAME/USRDIR/param/drawparam/bank.param", "p");
        put(env.mods(), "PTBR/menu/menu.tpf.dcx", dcx_encode_edge(make_tpf({{"Icon", tex_data("i")}, {"Title", tex_data("t", 128)}, {"Menu14", tex_data("P")}, {"Logo_03", tex_data("l", 128)}})));
        put(env.mods(), "PTBR/ptbr.json", "{}");
        put(env.mods(), "Remaster/menu/menu.tpf.dcx", dcx_encode_edge(make_tpf({{"Icon", tex_data("i")}, {"Title", tex_data("R", 256)}, {"Menu14", tex_data("m")}, {"Logo_03", tex_data("L", 64)}, {"Logo_04", tex_data("N", 96)}})));
        reopen();
    }
    void reopen() {
        ManagerOptions o = env.options();
        o.locate.game_dir = path_to_utf8(env.root.path() / "disc");
        auto m = Manager::open(o);
        CHECK_OK(m);
        mgr = std::move(m.value());
        CHECK_OK(mgr->set_order({{"PTBR", true}, {"Remaster", true}}));
    }
};

}  // namespace

TEST(merge_plan_names_what_each_mod_hides_in_plain_words) {
    Rig r;
    auto p = r.mgr->merge_plan();
    CHECK_OK(p);
    CHECK(p->disc_known);
    CHECK_EQ(p->items.size(), size_t(1));
    if (p->items.empty()) return;
    CHECK(p->items[0].combinable && p->items[0].needed);
    CHECK_EQ(p->items[0].mods, (std::vector<std::string>{"PTBR", "Remaster"}));
    CHECK_EQ(p->hidden.size(), size_t(1));
    const HiddenContent& h = p->hidden[0];
    CHECK_EQ(h.winner, std::string("PTBR"));
    CHECK_EQ(h.loser, std::string("Remaster"));
    CHECK(h.combinable);
    CHECK_EQ(h.textures, (std::vector<std::string>{"Logo_03", "Logo_04", "Title"}));
    CHECK(h.message_pt.find("esconde mudan\xC3\xA7" "as de \"Remaster\" no menu") != std::string::npos);
    CHECK(h.message_pt.find("Title") != std::string::npos);
    // check reports it as a warning, with the plain sentence beside the English one
    auto c = r.mgr->check();
    CHECK_OK(c);
    bool found = false;
    for (const auto& i : c->issues)
        if (i.code == "conflict.hidden_textures") {
            found = true;
            CHECK_EQ(i.severity, std::string("warning"));
            CHECK(!i.message_pt.empty() && i.message_pt != i.message);
        }
    CHECK(found);
    // and the plain look-only conflict view still says who wins
    auto cx = r.mgr->conflicts();
    CHECK(cx->files.size() == 1 && !cx->files[0].merged);
}

TEST(merge_apply_builds_one_pack_with_both_mods_and_puts_it_on_top) {
    Rig r;
    auto o = r.mgr->merge_apply();
    CHECK_OK(o);
    CHECK(o->action == MergeOutcome::Action::Built);
    {   // the automatic merge makes no restore point of its own (it used to leave one per step and push the real ones out)
        auto pts = r.mgr->restore_points();
        CHECK_OK(pts);
        for (const auto& pt : pts.value()) CHECK(pt.label.find("Merged") == std::string::npos);
    }
    const fs::path merged = r.env.mods() / kMergedModName / "menu" / "menu.tpf.dcx";
    CHECK(fs::exists(merged));
    auto pack = tpf_read_file(th::read_file(merged));
    CHECK_OK(pack);
    CHECK_EQ(pack->find("Menu14")->data, tex_data("P"));       // the translation's
    CHECK_EQ(pack->find("Title")->data, tex_data("R", 256));   // the other mod's
    CHECK_EQ(pack->find("Logo_04")->data, tex_data("N", 96));
    CHECK(fs::exists(r.env.mods() / kMergedModName / kMergeMarker));
    // on, above both
    auto list = r.mgr->list();
    CHECK_OK(list);
    CHECK_EQ(list->front().info.name, std::string(kMergedModName));
    CHECK(list->front().info.enabled);
    CHECK_EQ(list->front().info.kind, Kind::Look);
    // nothing is hidden any more, and the conflict view counts the pack as combined
    auto p = r.mgr->merge_plan();
    CHECK(p->hidden.empty());
    CHECK(p->up_to_date);
    auto cx = r.mgr->conflicts();
    for (const auto& f : cx->files)
        if (f.path == "menu/menu.tpf.dcx") CHECK(f.merged);
    {   // the pack the manager made is never part of a shared collection
        auto col = r.mgr->export_collection("x", "");
        CHECK_OK(col);
        for (const auto& it : col->items) CHECK(it.name != kMergedModName);
        CHECK_EQ(col->items.size(), size_t(2));
    }
    // a second call changes nothing
    auto again = r.mgr->merge_apply();
    CHECK(again->action == MergeOutcome::Action::Nothing);
    // the mods' own files were not touched
    CHECK(fs::exists(r.env.mods() / "PTBR" / "menu" / "menu.tpf.dcx"));
    // never in the mods folder besides the mods
    for (const std::string& n : th::mods_entries(r.env.mods())) CHECK(n == "PTBR" || n == "Remaster" || n == "load_order.txt" || n == kMergedModName);
}

TEST(merge_goes_stale_when_a_mod_changes_and_goes_away_when_not_needed) {
    Rig r;
    CHECK_OK(r.mgr->merge_apply());
    // the other mod changes: out of date, and apply rebuilds
    put(r.env.mods(), "Remaster/menu/menu.tpf.dcx", dcx_encode_edge(make_tpf({{"Icon", tex_data("i")}, {"Title", tex_data("Z", 512)}, {"Menu14", tex_data("m")}, {"Logo_03", tex_data("l", 128)}})));
    auto p = r.mgr->merge_plan();
    CHECK(!p->up_to_date);
    auto c = r.mgr->check();
    bool stale = false;
    for (const auto& i : c->issues) stale = stale || i.code == "merge.stale";
    CHECK(stale);
    auto o = r.mgr->merge_apply();
    CHECK_OK(o);
    CHECK(o->action == MergeOutcome::Action::Built);
    CHECK_EQ(tpf_read_file(th::read_file(r.env.mods() / kMergedModName / "menu" / "menu.tpf.dcx"))->find("Title")->data, tex_data("Z", 512));
    // turn the other mod off: nothing to combine, the combined mod is removed
    CHECK_OK(r.mgr->set_enabled("Remaster", false));
    auto gone = r.mgr->merge_apply();
    CHECK_OK(gone);
    CHECK(gone->action == MergeOutcome::Action::Removed);
    CHECK(!fs::exists(r.env.mods() / kMergedModName));
    auto none = r.mgr->merge_apply();
    CHECK(none->action == MergeOutcome::Action::Nothing);
}

TEST(merge_a_new_order_is_worked_out_again_and_a_cancelled_build_leaves_the_old_one) {
    Rig r;
    CHECK_OK(r.mgr->merge_apply());
    const fs::path merged = r.env.mods() / kMergedModName / "menu" / "menu.tpf.dcx";
    const std::string before = th::read_file(merged);
    const auto list = r.mgr->list().value();
    MoveSpec up;
    up.kind = MoveSpec::Kind::Up;
    CHECK_OK(r.mgr->move(list[2].info.name, up));   // the two mods change places
    auto p = r.mgr->merge_plan();
    CHECK_OK(p);
    CHECK(!p->up_to_date);
    const std::atomic<bool> stop{true};
    OpContext ctx;
    ctx.cancel = &stop;
    auto o = r.mgr->merge_apply(ctx);
    CHECK(!o.ok() && o.error().code == ErrorCode::Cancelled);
    CHECK_EQ(th::read_file(merged), before);
    CHECK_OK(r.mgr->merge_apply());
    CHECK(r.mgr->merge_plan()->up_to_date);
    CHECK_OK(r.mgr->move(list[1].info.name, up));   // and back: the same pack as at first
    CHECK_OK(r.mgr->merge_apply());
    CHECK_EQ(th::read_file(merged), before);
}

TEST(merge_a_copy_of_the_games_file_hides_nothing) {
    Rig r;
    put(r.env.mods(), "PTBR/menu/menu.tpf.dcx", th::read_file(r.env.root.path() / "disc/PS3_GAME/USRDIR/menu/menu.tpf.dcx"));   // a copy of the disc's file
    auto p = r.mgr->merge_plan();
    CHECK_OK(p);
    CHECK(p->items.empty());
    CHECK(p->hidden.empty());
}

TEST(merge_other_whole_file_overlaps_are_reported_but_not_combined) {
    Env env;
    put(env.mods(), "Top/script/a.lua", "top");
    put(env.mods(), "Low/script/a.lua", "low");
    put(env.mods(), "Same/script/a.lua", "top");          // identical to the winner: nothing lost
    put(env.mods(), "Top/script/b.lua", "same");
    put(env.mods(), "Low/script/b.lua", "same");
    auto m = env.open();
    CHECK_OK(m->set_order({{"Top", true}, {"Low", true}, {"Same", true}}));
    auto p = m->merge_plan();
    CHECK_OK(p);
    CHECK(!p->disc_known);
    CHECK_EQ(p->hidden.size(), size_t(1));
    CHECK_EQ(p->hidden[0].loser, std::string("Low"));
    CHECK(!p->hidden[0].combinable);
    CHECK_EQ(p->hidden[0].paths, (std::vector<std::string>{"script/a.lua"}));
    CHECK(p->hidden[0].message_pt.find("esconde 1 arquivo de \"Low\"") != std::string::npos);
    CHECK(m->merge_apply()->action == MergeOutcome::Action::Nothing);
}

TEST(merge_an_unreadable_pack_is_left_to_the_plain_overlap_report) {
    Rig r;
    put(r.env.mods(), "Remaster/menu/menu.tpf.dcx", "not a texture pack at all");
    auto p = r.mgr->merge_plan();
    CHECK_OK(p);
    CHECK(p->items.size() == 1 && !p->items[0].combinable && !p->items[0].why_not.empty());
    CHECK(r.mgr->merge_apply()->action == MergeOutcome::Action::Nothing);
}

TEST(classify_files_the_game_does_not_use_get_a_reason) {
    Rig r;
    put(r.env.mods(), "Extra/param/drawparam/a.parambnd", "p");
    put(r.env.mods(), "Extra/param/drawparam/a.parambnd.dcx", "d");
    put(r.env.mods(), "Extra/param/drawparam/a.parambnd.dcx.prev", "b");
    put(r.env.mods(), "Extra/param/drawparam/bank.param", "p");
    auto list = r.mgr->list();
    CHECK_OK(list);
    const ModInfo* extra = nullptr;
    for (const auto& v : list.value())
        if (v.info.name == "Extra") extra = &v.info;
    CHECK(extra != nullptr);
    CHECK_EQ(extra->unread_files, size_t(3));
    std::map<std::string, size_t> by;
    for (const auto& g : extra->unread) by[g.code] = g.count;
    CHECK_EQ(by["uncompressed_copy"], size_t(1));
    CHECK_EQ(by["backup_copy"], size_t(1));
    CHECK_EQ(by["loose_param"], size_t(1));
    auto c = r.mgr->check();
    bool seen = false;
    for (const auto& i : c->issues)
        if (i.code == "mod.unread_files" && i.subject == "Extra") {
            seen = true;
            CHECK_EQ(i.severity, std::string("info"));
            CHECK(!i.message_pt.empty());
        }
    CHECK(seen);
}

TEST(classify_a_european_language_folder_on_a_disc_without_it_gets_a_reason) {
    Rig r;
    put(r.env.mods(), "Frances/msg/french/item.msgbnd.dcx", "f");
    auto list = r.mgr->list();
    CHECK_OK(list);
    const ModInfo* mod = nullptr;
    for (const auto& v : list.value())
        if (v.info.name == "Frances") mod = &v.info;
    CHECK(mod != nullptr);
    if (!mod) return;
    CHECK_EQ(mod->unread.size(), size_t(1));
    if (!mod->unread.empty()) CHECK_EQ(mod->unread.front().code, std::string("other_language"));
}
