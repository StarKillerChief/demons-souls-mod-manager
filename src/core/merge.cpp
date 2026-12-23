// SPDX-License-Identifier: MIT
// Whole-file overlaps that hide a lower mod's changes, and the "Merged textures" mod that keeps both mods' textures.
// See include/desmm/merge.hpp.
#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <set>

#include "desmm/json.hpp"
#include "desmm/manager.hpp"
#include "desmm/merge.hpp"
#include "desmm/texmerge.hpp"
#include "desmm/util.hpp"

namespace desmm {

namespace fs = std::filesystem;

struct MergeWork {
    struct Pack {
        std::string path;       // lower case
        std::string rel;        // as the first mod spells it
        std::string bytes;      // the combined file
    };
    std::vector<Pack> packs;
    std::string signature;      // what the combined packs were built from
};

namespace {

bool ends(const std::string& s, const char* t) {
    const std::string x(t);
    return s.size() >= x.size() && s.compare(s.size() - x.size(), x.size(), x) == 0;
}

bool same_bytes(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    if (fs::file_size(a, ec) != fs::file_size(b, ec)) return false;
    std::ifstream fa(a, std::ios::binary), fb(b, std::ios::binary);
    if (!fa || !fb) return false;
    char x[1 << 16], y[1 << 16];
    while (fa && fb) {
        fa.read(x, sizeof x);
        fb.read(y, sizeof y);
        if (fa.gcount() != fb.gcount() || std::memcmp(x, y, size_t(fa.gcount())) != 0) return false;
    }
    return true;
}

std::string sig_of(const fs::path& p) {
    std::error_code ec;
    const auto size = fs::file_size(p, ec);
    const auto t = fs::last_write_time(p, ec).time_since_epoch().count();
    return std::to_string(uint64_t(size)) + ":" + std::to_string(int64_t(t));
}

std::string join(const std::vector<std::string>& v, size_t max, const char* sep = ", ") {
    std::string s;
    for (size_t i = 0; i < v.size() && i < max; ++i) s += (i ? sep : "") + v[i];
    if (v.size() > max) s += std::string(sep) + "...";
    return s;
}

// "menu/menu.tpf.dcx" -> "no menu"
std::string area_pt(const std::string& path) {
    const std::string top = path.substr(0, path.find('/'));
    static const std::map<std::string, std::string> names = {{"menu", "no menu"}, {"font", "nas fontes"}, {"msg", "nos textos"}, {"map", "nos mapas"}, {"sfx", "nos efeitos"},
                                                             {"parts", "nos equipamentos"}, {"chr", "nos personagens"}, {"obj", "nos objetos"}, {"sound", "no som"}, {"movie", "nos filmes"},
                                                             {"facegen", "nos rostos"}, {"item", "nos itens"}, {"param", "nos parametros do jogo"}, {"mtd", "nos materiais"}, {"shader", "nos shaders"}};
    auto it = names.find(top);
    return it == names.end() ? "em " + top : it->second;
}
std::string area_en(const std::string& path) { return "in " + path.substr(0, path.find('/')); }

bool is_merged_mod(const ModInfo& m) { return m.has_feature("desmm_merge"); }

}  // namespace

Result<MergeReport> Manager::merge_plan_unlocked(const std::vector<ModView>& views, MergeWork* work) {
    MergeReport rep;
    std::error_code ec;
    const fs::path usr = loc_.game_usrdir;
    rep.disc_known = !usr.empty() && fs::is_directory(usr, ec);

    // the mods the game uses, without the manager's own combined mod
    std::vector<ModInfo> infos;
    const ModView* merged_view = nullptr;
    for (const ModView& v : views) {
        if (is_merged_mod(v.info)) {
            merged_view = &v;
            continue;
        }
        infos.push_back(v.info);
    }
    rep.merged_mod_present = merged_view != nullptr;
    rep.merged_mod_on = merged_view && merged_view->info.enabled;
    const ConflictIndex idx = build_conflicts(infos, true);
    std::map<std::string, const ModInfo*> by_name;
    for (const ModInfo& m : infos) by_name[m.name] = &m;
    std::map<std::string, size_t> position;
    for (const ModView& v : views) position[v.info.name] = v.position;

    auto file_of = [&](const ModInfo& m, const std::string& low) -> fs::path {
        for (const ModFile& f : m.file_list)
            if (ascii_lower(f.rel) == low) return m.root / path_from_utf8(f.rel);
        return {};
    };
    auto rel_of = [&](const ModInfo& m, const std::string& low) -> std::string {
        for (const ModFile& f : m.file_list)
            if (ascii_lower(f.rel) == low) return f.rel;
        return low;
    };

    struct Group {
        HiddenContent h;
        std::set<std::string> tex;
    };
    std::map<std::pair<std::string, std::string>, Group> groups;   // (winner, loser) of combinable cases, then the others
    std::map<std::pair<std::string, std::string>, Group> others;
    std::string signature;

    for (const FileConflict& fc : idx.files) {
        if (fc.merged) continue;
        std::vector<const ModInfo*> prov;
        for (const std::string& n : fc.providers)
            if (auto it = by_name.find(n); it != by_name.end()) prov.push_back(it->second);
        if (prov.size() < 2) continue;
        const fs::path disc = rep.disc_known ? usr / path_from_utf8(fc.path) : fs::path();
        const bool disc_has = !disc.empty() && fs::is_regular_file(disc, ec);
        const bool is_tpf = ends(fc.path, ".tpf") || ends(fc.path, ".tpf.dcx");

        bool texture_route = false;
        if (is_tpf && disc_has) {
            texture_route = true;
            MergeItem item;
            item.path = fc.path;
            auto base_bytes = read_text_file(disc, 256ull << 20);
            Result<TpfFile> base = base_bytes.ok() ? tpf_read_file(base_bytes.value()) : Result<TpfFile>(base_bytes.error());
            std::vector<TpfFile> files;
            std::vector<const ModInfo*> changing;
            std::string why;
            if (!base.ok()) why = "the game's own file could not be read";
            for (size_t i = 0; i < prov.size() && why.empty(); ++i) {
                auto bytes = read_text_file(file_of(*prov[i], fc.path), 256ull << 20);
                auto tf = bytes.ok() ? tpf_read_file(bytes.value()) : Result<TpfFile>(bytes.error());
                if (!tf.ok()) {
                    why = "\"" + prov[i]->name + "\" has a texture pack the manager cannot read";
                    break;
                }
                if (tpf_changed(base.value(), tf.value()).empty()) continue;   // a copy of the game's own file: changes nothing
                files.push_back(std::move(tf.value()));
                changing.push_back(prov[i]);
            }
            if (!why.empty()) {
                item.mods = fc.providers;
                item.why_not = why;
                rep.items.push_back(std::move(item));
                texture_route = false;   // reported below as a plain overlap
            } else if (changing.size() >= 2) {
                // the winner's file is changing[0]'s; what of the others' textures does it not carry?
                for (size_t i = 0; i < changing.size(); ++i) item.mods.push_back(changing[i]->name);
                item.combinable = true;
                const TpfFile& top = files[0];
                for (size_t i = 1; i < changing.size(); ++i) {
                    std::vector<std::string> lost;
                    for (const std::string& n : tpf_changed(base.value(), files[i])) {
                        const TpfTexture* mine = files[i].find(n);
                        const TpfTexture* theirs = top.find(n);
                        if (!theirs || theirs->data != mine->data) lost.push_back(n);
                    }
                    if (lost.empty()) continue;
                    item.needed = true;
                    Group& g = groups[{changing[0]->name, changing[i]->name}];
                    g.h.winner = changing[0]->name;
                    g.h.loser = changing[i]->name;
                    g.h.paths.push_back(fc.path);
                    g.h.combinable = true;
                    for (const auto& n : lost) g.tex.insert(n);
                }
                std::vector<TpfLayer> layers;
                for (size_t i = changing.size(); i-- > 0;) layers.push_back({changing[i]->name, &files[i]});
                TpfMerge m = tpf_merge(base.value(), layers);
                item.given.assign(changing.size(), {});
                for (size_t li = 0; li < layers.size(); ++li) item.given[changing.size() - 1 - li] = m.given[li];
                for (const auto& [name, winner] : m.clashes) item.clashes.push_back(name + " (" + winner + ")");
                if (item.needed) {
                    signature += fc.path + "|";
                    for (const ModInfo* c : changing) signature += c->name + "=" + sig_of(file_of(*c, fc.path)) + ";";
                    signature += "\n";
                    if (work) {
                        MergeWork::Pack p;
                        p.path = fc.path;
                        p.rel = rel_of(*changing[0], fc.path);
                        p.bytes = ends(fc.path, ".dcx") ? dcx_encode_edge(tpf_write(m.merged)) : tpf_write(m.merged);
                        work->packs.push_back(std::move(p));
                    }
                }
                rep.items.push_back(std::move(item));
            }
        }
        if (texture_route) continue;

        // any other file: what the lower mods have in it that the winner's file and the game's own file do not
        const fs::path win = file_of(*prov[0], fc.path);
        for (size_t i = 1; i < prov.size(); ++i) {
            const fs::path lf = file_of(*prov[i], fc.path);
            if (win.empty() || lf.empty() || same_bytes(win, lf)) continue;
            if (disc_has && same_bytes(lf, disc)) continue;   // a copy of the game's own file: nothing to lose
            Group& g = others[{prov[0]->name, prov[i]->name}];
            g.h.winner = prov[0]->name;
            g.h.loser = prov[i]->name;
            g.h.paths.push_back(fc.path);
        }
    }

    // the combined mod: is it what the mods need now?
    const bool need = !signature.empty();
    bool fresh = true;
    if (merged_view) {
        auto marker = read_text_file(merged_view->info.folder / kMergeMarker, 1u << 20);
        std::string have;
        if (marker.ok()) {
            auto j = Json::parse(marker.value());
            if (j.ok()) have = j->str("signature");
        }
        fresh = need && have == signature && merged_view->info.enabled;
        // above every mod it combines
        if (fresh)
            for (const ModInfo& m : infos)
                if (m.enabled && signature.find(m.name + "=") != std::string::npos && position[m.name] < merged_view->position) fresh = false;
        rep.up_to_date = fresh;
    } else {
        rep.up_to_date = !need;
    }
    if (work) work->signature = signature;

    auto finish = [&](std::map<std::pair<std::string, std::string>, Group>& m, bool combinable) {
        for (auto& [key, g] : m) {
            HiddenContent h = std::move(g.h);
            h.count = h.paths.size();
            h.combinable = combinable;
            h.textures.assign(g.tex.begin(), g.tex.end());
            const std::string area_p = area_pt(h.paths.front()), area_e = area_en(h.paths.front());
            if (combinable) {
                h.message = "\"" + h.winner + "\" hides changes of \"" + h.loser + "\" " + area_e + " (textures: " + join(h.textures, 6) + "). The manager can combine the two.";
                h.message_pt = "\"" + h.winner + "\" esconde mudan\xC3\xA7" "as de \"" + h.loser + "\" " + area_p + " (texturas: " + join(h.textures, 6) +
                               "). O gerenciador pode combinar os dois mods para manter as mudan\xC3\xA7" "as de ambos.";
            } else {
                h.message = "\"" + h.winner + "\" hides " + std::to_string(h.count) + " file(s) of \"" + h.loser + "\" (" + join(h.paths, 3) + "): the game uses only the higher mod's copy.";
                h.message_pt = "\"" + h.winner + "\" esconde " + std::to_string(h.count) + (h.count == 1 ? " arquivo" : " arquivos") + " de \"" + h.loser + "\" (" + join(h.paths, 3) +
                               "): o jogo usa s\xC3\xB3 a c\xC3\xB3pia do mod de cima. Suba \"" + h.loser + "\" na ordem se preferir os arquivos dele.";
            }
            // a combined mod that is up to date already keeps both: nothing is hidden then
            if (combinable && rep.merged_mod_present && rep.up_to_date) continue;
            rep.hidden.push_back(std::move(h));
        }
    };
    finish(groups, true);
    finish(others, false);
    if (!rep.disc_known) rep.notes.push_back("The game's own files are not known, so textures cannot be compared: only whole-file overlaps are reported.");
    return rep;
}

Result<MergeReport> Manager::merge_plan() {
    std::lock_guard<std::mutex> lock(mu_);
    (void)apply_pending_unlocked();
    auto views = list_unlocked(true);
    if (!views.ok()) return views.error();
    return merge_plan_unlocked(views.value(), nullptr);
}

Result<MergeOutcome> Manager::merge_apply(const OpContext& ctx) {
    MergeOutcome out;
    std::string remove_name;
    {
        std::lock_guard<std::mutex> lock(mu_);
        ProcessLock plock_;
        if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
        ++proc_lock_depth_;
        struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
        (void)apply_pending_unlocked();
        auto views = list_unlocked(true);
        if (!views.ok()) return views.error();
        MergeWork work;
        auto plan = merge_plan_unlocked(views.value(), &work);
        if (!plan.ok()) return plan.error();
        out.report = plan.value();
        out.mod = kMergedModName;
        if (work.packs.empty()) {
            if (plan->merged_mod_present) remove_name = kMergedModName;
            else return out;
        } else if (plan->merged_mod_present && plan->up_to_date) {
            for (const auto& p : work.packs) out.files.push_back(p.path);
            return out;
        } else {
            if (auto ov = order_unlocked(); ov.ok()) {
                if (auto st = refuse_with_profile(ov.value()); !st.ok()) return st.error();
            }
            std::error_code ec;
            const fs::path stage = staging_dir() / path_from_utf8("merge-" + std::to_string(now()));
            remove_all_quiet(stage);
            for (const auto& p : work.packs) {
                const fs::path f = stage / path_from_utf8(p.rel);
                fs::create_directories(f.parent_path(), ec);
                if (auto st = write_file_atomic(f, p.bytes); !st.ok()) {
                    remove_all_quiet(stage);
                    return st.error();
                }
                out.files.push_back(p.path);
            }
            Json marker = Json::object_();
            marker.set("made_by", "Demon's Souls mod manager");
            marker.set("note", "Built on this PC from the mods' own files; never share this folder. The manager rebuilds it when a mod changes.");
            marker.set("signature", work.signature);
            Json files = Json::array_();
            for (const auto& p : work.packs) files.push(p.path);
            marker.set("files", std::move(files));
            if (auto st = write_file_atomic(stage / kMergeMarker, marker.dump(2)); !st.ok()) {
                remove_all_quiet(stage);
                return st.error();
            }
            InstallRequest ir;
            ir.staged_folder = stage;
            ir.name = kMergedModName;
            ir.enable = true;
            ir.replace = plan->merged_mod_present;
            ir.source.kind = "merged";
            ir.version = "1";
            ir.reason = "merge";
            auto r = install_unlocked(ir, ctx, 0, 100);
            if (!r.ok()) {
                remove_all_quiet(stage);
                return r.error();
            }
            // above every mod it combines, and on
            if (auto ov = order_unlocked(); ov.ok()) {
                auto next = order_set_enabled(ov->effective, kMergedModName, true);
                if (next.ok()) {
                    MoveSpec ms;
                    ms.kind = MoveSpec::Kind::Top;
                    auto moved = order_move(next.value(), kMergedModName, ms);
                    if (moved.ok()) (void)commit_order(moved.value());
                }
            }
            out.action = MergeOutcome::Action::Built;
            return out;
        }
    }
    if (!remove_name.empty()) {
        if (auto st = uninstall(remove_name, ctx); !st.ok()) return st.error();
        if (!last_uninstall_point_.empty()) (void)restore_->remove(last_uninstall_point_);   // removing the combined mod is the manager's own tidy-up, not a player action
        last_uninstall_point_.clear();
        out.action = MergeOutcome::Action::Removed;
    }
    return out;
}

}  // namespace desmm
