// SPDX-License-Identifier: MIT
// Whole-file overlaps that hide a lower mod's changes, and the "Combined mods" mod that keeps what two mods change apart.
// See include/desmm/merge.hpp.
#include <algorithm>
#include <atomic>
#include <cstring>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <thread>
#include <new>
#include <stdexcept>

#include "desmm/json.hpp"
#include "desmm/manager.hpp"
#include "desmm/merge.hpp"
#include "desmm/sha256.hpp"
#include "desmm/texmerge.hpp"
#include "desmm/util.hpp"

namespace desmm {

namespace fs = std::filesystem;

struct MergeWork {
    struct Pack {
        std::string path;       // lower case
        std::string rel;        // as the first mod spells it
        std::string bytes;      // the combined file: filled only when the mod is built
        std::string signature = {};   // this file's line of the signature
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

const ModFile* file_in(const ModInfo& m, const std::string& low) {
    for (const ModFile& f : m.file_list)
        if (ascii_lower(f.rel) == low) return &f;
    return nullptr;
}

// every file of a release is in the mod, byte for byte
bool is_release(const ModInfo& m, const FileSums& sums, std::map<std::string, std::string>& seen) {
    if (sums.empty()) return false;
    for (const auto& [rel, sum] : sums) {
        const ModFile* f = file_in(m, rel);
        if (!f) return false;
        const std::string path = path_to_utf8(m.root / path_from_utf8(f->rel));
        auto it = seen.find(path);
        if (it == seen.end()) {
            auto bytes = read_text_file(path_from_utf8(path), 64u << 20);
            it = seen.emplace(path, bytes.ok() ? sha256_hex(bytes.value()) : std::string()).first;
        }
        if (it->second != sum) return false;
    }
    return true;
}

// --- one file that several mods change ---

struct PathPlan {
    enum class Kind { Combinable, SamePicture, WholeFile };
    struct Part {   // what one mod's copy hides of another's
        Kind kind = Kind::WholeFile;
        std::string winner, loser;
        std::set<std::string> textures;
        bool mark = false;            // the lock-on mark is one of them
        bool nothing_shows = false;   // nothing the lower mod changes in this file is left
    };
    std::optional<MergeItem> item;
    std::vector<Part> parts;
    std::string signature;            // the item's line in the combined mod's marker, when it is needed
};

fs::path file_of(const ModInfo& m, const std::string& low) {
    const ModFile* f = file_in(m, low);
    return f ? m.root / path_from_utf8(f->rel) : fs::path();
}

/// A few at a time: these files are large, and a game may be running beside us.
void in_parallel(size_t n, const std::function<void(size_t)>& fn) {
    const size_t threads = std::min<size_t>({n, 3, std::max(1u, std::thread::hardware_concurrency() / 2)});
    if (threads < 2) {
        for (size_t i = 0; i < n; ++i) fn(i);
        return;
    }
    std::atomic<size_t> next{0};
    std::vector<std::thread> pool;
    for (size_t t = 0; t < threads; ++t)
        pool.emplace_back([&] {
            for (size_t i = next++; i < n; i = next++) fn(i);
        });
    for (std::thread& t : pool) t.join();
}

Result<TpfFile> read_pack(const fs::path& f) {
    auto bytes = read_text_file(f, 256ull << 20);
    return bytes.ok() ? tpf_read_file(bytes.value()) : Result<TpfFile>(bytes.error());
}

/// One combined file: the game's own pack with every mod's changes on it, the highest mod (the first here) last.
Result<std::string> combine_pack(const std::string& path, const std::vector<const ModInfo*>& mods, const fs::path& usr) {
    auto base = read_pack(usr / path_from_utf8(path));
    if (!base.ok()) return base.error();
    std::vector<TpfFile> files;
    for (const ModInfo* m : mods) {
        auto f = read_pack(file_of(*m, path));
        if (!f.ok()) return f.error();
        files.push_back(std::move(f.value()));
    }
    std::vector<TpfLayer> layers;
    for (size_t i = mods.size(); i-- > 0;) layers.push_back({mods[i]->name, &files[i]});
    const TpfMerge m = tpf_merge(base.value(), layers);
    return ends(path, ".dcx") ? dcx_encode_edge(tpf_write(m.merged)) : tpf_write(m.merged);
}

PathPlan plan_path(const std::string& path, const std::vector<const ModInfo*>& prov, const fs::path& usr, bool disc_known);

/// A pack that asks for more memory than this PC has is a file the manager cannot read, not the end of the program.
PathPlan plan_or_whole_file(const std::string& path, const std::vector<const ModInfo*>& prov, const fs::path& usr, bool disc_known) {
    try {
        return plan_path(path, prov, usr, disc_known);
    } catch (const std::bad_alloc&) {
    } catch (const std::length_error&) {
    }
    PathPlan out;
    for (size_t i = 1; i < prov.size(); ++i) out.parts.push_back({PathPlan::Kind::WholeFile, prov[0]->name, prov[i]->name, {}, false, false});
    return out;
}

/// Reads only. prov: the mods with this file, the highest first (two or more).
PathPlan plan_path(const std::string& path, const std::vector<const ModInfo*>& prov, const fs::path& usr, bool disc_known) {
    PathPlan out;
    std::error_code ec;
    const fs::path disc = disc_known ? usr / path_from_utf8(path) : fs::path();
    const bool disc_has = !disc.empty() && fs::is_regular_file(disc, ec);
    // a plain copy the game never opens (it opens "<file>.dcx"): no mod loses anything there
    if (disc_has && opens_only_compressed(path) && fs::is_regular_file(usr / path_from_utf8(path + ".dcx"), ec)) return out;

    if ((ends(path, ".tpf") || ends(path, ".tpf.dcx")) && disc_has) {
        MergeItem item;
        item.path = path;
        Result<TpfFile> base = read_pack(disc);
        std::vector<TpfFile> files;
        std::vector<const ModInfo*> changing;
        std::string why;
        if (!base.ok()) why = "the game's own file could not be read";
        for (size_t i = 0; i < prov.size() && why.empty(); ++i) {
            auto tf = read_pack(file_of(*prov[i], path));
            if (!tf.ok()) {
                why = "\"" + prov[i]->name + "\" has a texture pack the manager cannot read";
                break;
            }
            if (tpf_changed(base.value(), tf.value()).empty()) continue;   // a copy of the game's own file: changes nothing
            files.push_back(std::move(tf.value()));
            changing.push_back(prov[i]);
        }
        if (why.empty()) {
            if (changing.size() < 2) return out;
            // the winner's file is changing[0]'s. Of each lower mod's textures: which would combining bring back, and
            // which stay hidden because a higher mod changes the very same picture?
            for (const ModInfo* c : changing) item.mods.push_back(c->name);
            item.combinable = true;
            const TpfFile& top = files[0];
            std::vector<TpfLayer> layers;
            for (size_t i = changing.size(); i-- > 0;) layers.push_back({changing[i]->name, &files[i]});
            TpfMerge m = tpf_merge(base.value(), layers);
            item.given.assign(changing.size(), {});
            for (size_t li = 0; li < layers.size(); ++li) item.given[changing.size() - 1 - li] = m.given[li];
            for (size_t i = 1; i < changing.size(); ++i) {
                size_t kept = 0;
                PathPlan::Part back{PathPlan::Kind::Combinable, changing[0]->name, changing[i]->name, {}, false, false};
                std::map<size_t, PathPlan::Part> hidden;   // by the mod above that hides it
                for (const std::string& n : tpf_changed(base.value(), files[i])) {
                    const TpfTexture* game = base->find(n);
                    const TpfTexture* mine = files[i].find(n);
                    const TpfTexture* theirs = top.find(n);
                    const TpfTexture* result = m.merged.find(n);
                    const Survives s = result ? change_survives(game, *mine, *result) : Survives::None;
                    if (s != Survives::None) ++kept;
                    if (s != Survives::None && (!theirs || theirs->data != mine->data)) {
                        item.needed = true;
                        back.textures.insert(n);
                    }
                    if (s == Survives::All) continue;
                    // the highest mod above this one that changes the same picture
                    for (size_t j = 0; j < i; ++j) {
                        const TpfTexture* higher = files[j].find(n);
                        if (!higher || higher->data == mine->data || (game && higher->data == game->data && higher->entry == game->entry)) continue;
                        if (s == Survives::AllButReticle && !changes_reticle(game, *higher)) continue;
                        PathPlan::Part& h = hidden[j];
                        h.kind = PathPlan::Kind::SamePicture;
                        h.winner = changing[j]->name;
                        h.loser = changing[i]->name;
                        h.textures.insert(n);
                        h.mark = h.mark || (changes_reticle(game, *mine) && changes_reticle(game, *higher));
                        item.clashes.push_back(n + " (" + changing[j]->name + " over " + changing[i]->name + ")");
                        break;
                    }
                }
                if (!back.textures.empty()) out.parts.push_back(std::move(back));
                for (auto& [j, h] : hidden) {
                    h.nothing_shows = kept == 0;
                    out.parts.push_back(std::move(h));
                }
            }
            if (item.needed) {
                out.signature = path + "|";
                for (const ModInfo* c : changing) out.signature += c->name + "=" + sig_of(file_of(*c, path)) + ";";
                out.signature += "\n";
            }
            out.item = std::move(item);
            return out;
        }
        for (const ModInfo* p : prov) item.mods.push_back(p->name);
        item.why_not = why;
        out.item = std::move(item);   // and reported below as a plain overlap
    }

    // any other file: what the lower mods have in it that the winner's file and the game's own file do not
    const fs::path win = file_of(*prov[0], path);
    for (size_t i = 1; i < prov.size(); ++i) {
        const fs::path lf = file_of(*prov[i], path);
        if (win.empty() || lf.empty() || same_bytes(win, lf)) continue;
        if (disc_has && same_bytes(lf, disc)) continue;   // a copy of the game's own file: nothing to lose
        out.parts.push_back({PathPlan::Kind::WholeFile, prov[0]->name, prov[i]->name, {}, false, false});
    }
    return out;
}

// The names the combined mod had before: a folder of one of these, made by us (it has our marker), is renamed.
constexpr const char* kOldMergedModName = "Merged textures (made by the manager)";

}  // namespace

struct MergeCache {
    std::map<std::string, std::shared_ptr<const PathPlan>> paths;
};
std::shared_ptr<MergeCache> make_merge_cache() { return std::make_shared<MergeCache>(); }

void Manager::migrate_merged_unlocked() {
    const fs::path old = loc_.mods_dir / path_from_utf8(kOldMergedModName), next = loc_.mods_dir / path_from_utf8(kMergedModName);
    std::error_code ec;
    if (!fs::is_regular_file(old / kMergeMarker, ec) || running_unlocked()) return;
    const Profile profile = read_profile(loc_.profile_file, loc_.mods_dir, loc_.plugins_allowed);
    for (const ProfilePackage& p : profile.packages)
        if (ascii_lower(p.name) == ascii_lower(kOldMergedModName)) return;   // the player's own profile names it: leave it
    if (auto st = check_mod_write(write_scope(), kOldMergedModName, {}); !st.ok()) return;
    ProcessLock own;
    if (proc_lock_depth_ == 0 && !own.acquire(loc_.manager_dir / "manager.lock", 0)) return;
    refresh_state_unlocked();
    ParsedOrder parsed;
    std::vector<std::string> dropped;
    if (!read_order(loc_.mods_dir, &parsed, &dropped).ok()) return;
    const bool both = fs::exists(next, ec);
    if (both) {   // a restore brought the old one back beside the new one: the old one is a generated copy
        if (!trash_folder(loc_.manager_dir, old, kOldMergedModName, now()).ok()) return;
    } else if (!rename_retry(old, next).ok()) {
        return;
    }
    hashes_->forget(old);
    auto renamed = [&](std::vector<OrderEntry> entries) {
        std::vector<OrderEntry> out;
        for (OrderEntry e : entries) {
            if (e.name == kOldMergedModName) {
                if (both) continue;
                e.name = kMergedModName;
            }
            out.push_back(std::move(e));
        }
        return out;
    };
    std::error_code e2;
    if (fs::exists(loc_.mods_dir / "load_order.txt", e2)) {
        ParsedOrder p;
        p.entries = renamed(parsed.entries);
        (void)write_order(loc_.mods_dir, resolve_order(p, subfolder_names(loc_.mods_dir)));
    }
    if (state_.pending_order) state_.pending_order = renamed(*state_.pending_order);
    if (auto it = state_.mods.find(kOldMergedModName); it != state_.mods.end()) {
        if (!both) state_.mods[kMergedModName] = it->second;
        state_.mods.erase(kOldMergedModName);
    }
    (void)save_state_unlocked();
}

// Better Archstones and Storm Ruler Anywhere, both on: which versions, and can they be made to work together? Reads only.
void Manager::plan_pair_unlocked(const std::vector<ModView>& views, MergeReport& rep, std::string* signature) {
    const PairRecipe& rc = opt_.pair_recipe ? *opt_.pair_recipe : builtin_pair_recipe();
    std::map<std::string, std::string> seen;
    const ModView *ba = nullptr, *sr = nullptr;
    std::string version;
    for (const ModView& v : views) {
        const ModInfo& m = v.info;
        if (!m.usable() || !m.enabled || is_merged_mod(m)) continue;
        if (!sr && is_release(m, rc.ruler, seen)) {
            sr = &v;
            continue;
        }
        for (const auto& [name, sums] : rc.archstones)
            if (!ba && is_release(m, sums, seen)) ba = &v, version = name;
    }
    if (!ba || !sr) return;
    PairState& p = rep.pair;
    p.archstones = ba->info.name;
    p.ruler = sr->info.name;
    p.version = version;
    p.state = "cannot";
    const bool own = rc.authors_own.count(version) > 0;
    if (!own && !rc.mergeable.count(version)) {
        p.why = "version";
        return;
    }
    std::error_code ec;
    std::set<std::string> files;
    for (const auto& [rel, sum] : rc.archstones.at(version)) files.insert(rel);
    if (!own) {
        if (!rc.keeps_unlocks.count(version))
            for (const std::string& rel : rc.unlock_files) files.insert(rel);
        for (const std::string& rel : files)
            if (!rc.archstones.at(version).count(rel) && (loc_.game_usrdir.empty() || !fs::is_regular_file(loc_.game_usrdir / path_from_utf8(rel.substr(0, rel.size() - 5)), ec))) {
                p.why = "game";
                return;
            }
    }
    // a file a third mod wins is left to it: that conflict shows as any other
    std::set<std::string> taken;
    for (const ModView& v : views) {
        if (is_merged_mod(v.info) || !v.info.usable() || !v.info.enabled) continue;
        if (&v == ba || &v == sr) break;   // the views are in load order: everything from here on is below the pair
        for (const std::string& rel : files)
            if (file_in(v.info, rel)) taken.insert(rel);
    }
    for (const std::string& rel : files)
        if (!taken.count(rel)) p.files.push_back(rel);
    if (p.files.empty()) {
        p.state.clear();
        return;
    }
    p.state = "combined";
    for (const std::string& rel : p.files) {
        *signature += "pair|" + rel + "|" + version + "|";
        for (const ModView* v : {ba, sr})
            if (const ModFile* f = file_in(v->info, rel)) *signature += v->info.name + "=" + sig_of(v->info.root / path_from_utf8(f->rel)) + ";";
            else *signature += v->info.name + "=;";
        *signature += "\n";
    }
    // building needs the kept download; a combination already made for exactly these files does not
    const auto cached = ba->meta.archive_sha256.empty() ? fs::path() : archive_cache_path(loc_.manager_dir / "cache", ba->meta.archive_sha256);
    if (!own && (cached.empty() || !fs::exists(cached, ec))) {
        std::string have;
        for (const ModView& v : views)
            if (is_merged_mod(v.info))
                if (auto marker = read_text_file(v.info.folder / kMergeMarker, 1u << 20); marker.ok())
                    if (auto j = Json::parse(marker.value()); j.ok()) have = j->str("signature");
        if (have.find(*signature) == std::string::npos) {
            p.state = "cannot";
            p.why = "no_copy";
            p.files.clear();
            signature->clear();
        }
    }
}

Status Manager::build_pair_unlocked(const std::vector<ModView>& views, const PairState& pair, MergeWork& work, const OpContext& ctx) {
    const PairRecipe& rc = opt_.pair_recipe ? *opt_.pair_recipe : builtin_pair_recipe();
    const ModView *ba = nullptr, *sr = nullptr;
    for (const ModView& v : views) {
        if (v.info.name == pair.archstones) ba = &v;
        if (v.info.name == pair.ruler) sr = &v;
    }
    if (!ba || !sr) return make_error(ErrorCode::NotFound, pair.archstones, "The mods to combine are not there.", "");
    auto read = [](const fs::path& f) { return read_text_file(f, 64u << 20); };
    auto of = [&](const ModView& v, const std::string& rel) {
        const ModFile* f = file_in(v.info, rel);
        return f ? v.info.root / path_from_utf8(f->rel) : fs::path();
    };
    if (rc.authors_own.count(pair.version)) {   // the ruler mod's own files are exactly this version plus the ruler
        for (const std::string& rel : pair.files) {
            auto b = read(of(*sr, rel));
            if (!b.ok()) return b.error();
            work.packs.push_back({rel, rel, std::move(b.value())});
        }
        return ok_status();
    }
    // the version the ruler lines are read against, built again from the Better Archstones download the manager kept
    const auto from = rc.base_version.find(pair.version);
    if (from == rc.base_version.end()) return make_error(ErrorCode::NotFound, pair.version, "This version cannot be combined.", "");
    const std::string base_name_ = from->second;
    const std::set<std::string> drop = rc.keeps_unlocks.count(pair.version) ? std::set<std::string>() : rc.unlock_lines;
    std::error_code ec;
    const fs::path cached = archive_cache_path(loc_.manager_dir / "cache", ba->meta.archive_sha256);
    auto an = ArchiveAnalysis{};
    ZipArchive zip;
    if (auto a = analyze_unlocked(cached, &zip); a.ok()) an = std::move(a.value());
    else return a.error();
    size_t base_index = an.conversion.variants.size();
    for (size_t i = 0; i < an.conversion.variants.size(); ++i)
        if (an.conversion.variants[i].name == base_name_) base_index = i;
    if (base_index == an.conversion.variants.size()) return make_error(ErrorCode::NotFound, pair.archstones, "The kept download does not have the version the two mods share.", "");
    const fs::path base_dir = staging_dir() / path_from_utf8("pair-base-" + std::to_string(now()));
    fs::create_directories(staging_dir(), ec);
    struct Tidy {
        fs::path p;
        ~Tidy() { remove_all_quiet(p); }
    } tidy{base_dir};
    if (auto st = build_conversion(zip, an.conversion, base_index, loc_.game_usrdir, base_dir, staging_dir() / path_from_utf8("pair-src-" + std::to_string(now())), pair.archstones, ctx); !st.ok())
        return st;

    // the shared script every map has: its base is the same in all of the base version's maps
    std::map<std::string, std::string> script_bases;
    for (const auto& [rel, sum] : rc.archstones.at(base_name_)) {
        auto b = read(base_dir / path_from_utf8(rel));
        if (!b.ok()) return b.error();
        auto plain = dcx_decode(b.value());
        if (!plain.ok()) return plain.error();
        auto entries = bnd3_read(plain.value());
        if (!entries.ok()) return entries.error();
        for (Bnd3File& e : entries.value())
            if (ascii_lower(e.name).find("global_event.lua") != std::string::npos) script_bases.emplace(e.name, std::move(e.data));
        if (!script_bases.empty()) break;
    }
    for (const std::string& rel : pair.files) {
        const fs::path disc = loc_.game_usrdir / path_from_utf8(rel.substr(0, rel.size() - 5));   // the game's own unlocked twin of the .sdat
        const fs::path mine = of(*ba, rel), theirs = of(*sr, rel);
        auto ours = read(mine.empty() ? disc : mine);
        auto base = read(fs::exists(base_dir / path_from_utf8(rel), ec) ? base_dir / path_from_utf8(rel) : disc);
        auto ruler = read(theirs);
        if (!ours.ok()) return ours.error();
        if (!base.ok()) return base.error();
        if (!ruler.ok()) return ruler.error();
        auto made = combine_script_archive(base.value(), ours.value(), ruler.value(), script_bases, drop);
        if (!made.ok()) return made.error();
        work.packs.push_back({rel, rel, std::move(made.value())});
    }
    return ok_status();
}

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
    std::map<std::pair<std::string, std::string>, Group> same;   // both change the same picture: combining cannot keep both
    std::set<std::pair<std::string, std::string>> mark, nothing_shows;
    std::string signature;
    std::string pair_signature;
    plan_pair_unlocked(views, rep, &pair_signature);
    const std::set<std::string> paired(rep.pair.files.begin(), rep.pair.files.end());

    // What each file comes to depends only on that file of those mods, in that order: remembered, so a change of order works out
    // only the files whose mods changed places.
    struct Job {
        const FileConflict* fc;
        std::vector<const ModInfo*> prov;
        std::string key;
        std::shared_ptr<const PathPlan> plan;
    };
    std::vector<Job> jobs;
    for (const FileConflict& fc : idx.files) {
        if (fc.merged) continue;
        // the two mods the manager makes work together: nothing of theirs is lost to each other in these files
        if (rep.pair.state == "combined" && paired.count(fc.path)) continue;
        Job j{&fc, {}, {}, nullptr};
        for (const std::string& n : fc.providers)
            if (auto it = by_name.find(n); it != by_name.end()) j.prov.push_back(it->second);
        if (j.prov.size() < 2) continue;
        j.key = fc.path + "|" + (rep.disc_known ? path_to_utf8(usr) + "=" + sig_of(usr / path_from_utf8(fc.path)) : std::string());
        for (const ModInfo* m : j.prov) j.key += "|" + m->name + "=" + sig_of(file_of(*m, fc.path));
        if (auto it = merge_cache_->paths.find(j.key); it != merge_cache_->paths.end()) j.plan = it->second;
        jobs.push_back(std::move(j));
    }
    std::vector<Job*> missing;
    for (Job& j : jobs)
        if (!j.plan) missing.push_back(&j);
    in_parallel(missing.size(), [&](size_t i) { missing[i]->plan = std::make_shared<const PathPlan>(plan_or_whole_file(missing[i]->fc->path, missing[i]->prov, usr, rep.disc_known)); });
    if (merge_cache_->paths.size() > 4000) merge_cache_->paths.clear();
    for (const Job& j : jobs) {
        merge_cache_->paths[j.key] = j.plan;
        for (const PathPlan::Part& part : j.plan->parts) {
            const std::pair<std::string, std::string> key{part.winner, part.loser};
            Group& g = (part.kind == PathPlan::Kind::Combinable ? groups : part.kind == PathPlan::Kind::SamePicture ? same : others)[key];
            g.h.winner = part.winner;
            g.h.loser = part.loser;
            g.h.paths.push_back(j.fc->path);
            g.tex.insert(part.textures.begin(), part.textures.end());
            if (part.mark) mark.insert(key);
            if (part.nothing_shows) nothing_shows.insert(key);
        }
        if (j.plan->item) {
            rep.items.push_back(*j.plan->item);
            if (j.plan->item->needed) {
                signature += j.plan->signature;
                if (work) work->packs.push_back({j.fc->path, rel_of(*by_name.at(j.plan->item->mods.front()), j.fc->path), {}, j.plan->signature});
            }
        }
    }

    signature += pair_signature;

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
                               "). O Mod Manager pode combinar os dois mods para manter as mudan\xC3\xA7" "as de ambos.";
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
    for (auto& [key, g] : same) {
        HiddenContent h = std::move(g.h);
        h.count = h.paths.size();
        h.textures.assign(g.tex.begin(), g.tex.end());
        h.same_picture = true;
        h.lock_on_mark = mark.count(key) > 0;
        const std::string w = "\"" + h.winner + "\"", l = "\"" + h.loser + "\"";
        std::string what = join(h.textures, 6), what_pt = what;
        if (mark.count(key)) {
            what += "; the lock-on mark is one of the things both change";
            what_pt += "; a mira de travamento \xC3\xA9 uma das coisas que os dois mudam";
        }
        h.message = w + " and " + l + " both change the same picture " + area_en(h.paths.front()) + " (" + what + "): " +
                    (mark.count(key) && h.textures.size() == 1 ? "for that part, only " : "there, only ") + w + "'s version shows. Combining cannot keep both." +
                    (nothing_shows.count(key) ? " Nothing of " + l + " shows in that file." : "") + " To see " + l + "'s instead, move it above " + w + ".";
        h.message_pt = w + " e " + l + " mudam a mesma imagem " + area_pt(h.paths.front()) + " (" + what_pt + "): ali s\xC3\xB3 aparece a vers\xC3\xA3o de " + w +
                       ". Combinar n\xC3\xA3o mant\xC3\xA9m as duas." + (nothing_shows.count(key) ? " Nesse arquivo, nada de " + l + " aparece." : "") + " Para ver a de " + l +
                       ", suba " + l + " acima de " + w + ".";
        rep.hidden.push_back(std::move(h));
    }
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
    std::optional<Diagnostic> failed;
    {
        std::lock_guard<std::mutex> lock(mu_);
        ProcessLock plock_;
        if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
        ++proc_lock_depth_;
        struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
        (void)apply_pending_unlocked();
        migrate_merged_unlocked();
        auto views = list_unlocked(true);
        if (!views.ok()) return views.error();
        MergeWork work;
        auto plan = merge_plan_unlocked(views.value(), &work);
        if (!plan.ok()) return plan.error();
        out.report = plan.value();
        out.mod = kMergedModName;
        for (const ModView& v : views.value())   // an old-named one that could not be renamed yet stays itself
            if (is_merged_mod(v.info) && ascii_lower(v.info.name) != ascii_lower(kMergedModName) && !plan->up_to_date) out.mod = v.info.name;
        if (plan->pair.state == "combined" && !(plan->merged_mod_present && plan->up_to_date))
            if (auto st = build_pair_unlocked(views.value(), plan->pair, work, ctx); !st.ok()) {
                // never leave a combination made for other versions on top of these ones
                if (!plan->merged_mod_present) return st.error();
                failed = st.error();
                work.packs.clear();
            }
        const bool pair_kept = plan->pair.state == "combined" && plan->merged_mod_present && plan->up_to_date;
        if (failed || (work.packs.empty() && !pair_kept)) {
            if (plan->merged_mod_present) remove_name = out.mod;
            else return out;
        } else if (plan->merged_mod_present && plan->up_to_date) {
            for (const auto& p : work.packs) out.files.push_back(p.path);
            if (pair_kept) out.files.insert(out.files.end(), plan->pair.files.begin(), plan->pair.files.end());
            return out;
        } else {
            if (auto ov = order_unlocked(); ov.ok()) {
                if (auto st = refuse_with_profile(ov.value()); !st.ok()) return st.error();
            }
            std::error_code ec;
            // only what changed is made again: a file combined from the same copies, in the same order, is taken over from the folder we have
            std::map<std::string, const ModInfo*> by_name;
            const ModInfo* present = nullptr;
            std::string had;
            for (const ModView& v : views.value()) {
                by_name[v.info.name] = &v.info;
                if (is_merged_mod(v.info)) present = &v.info;
            }
            if (present)
                if (auto marker = read_text_file(present->folder / kMergeMarker, 1u << 20); marker.ok())
                    if (auto j = Json::parse(marker.value()); j.ok()) had = "\n" + j->str("signature");
            std::vector<MergeWork::Pack*> todo;
            for (MergeWork::Pack& p : work.packs) {
                if (!p.bytes.empty()) continue;   // the pair's scripts are made already
                if (present && had.find("\n" + p.signature) != std::string::npos)
                    if (auto b = read_text_file(file_of(*present, p.path), 256ull << 20); b.ok() && !b->empty()) p.bytes = std::move(b.value());
                if (p.bytes.empty()) todo.push_back(&p);
            }
            std::vector<std::optional<Diagnostic>> wrong(todo.size());
            in_parallel(todo.size(), [&](size_t i) {
                std::vector<const ModInfo*> mods;
                for (const MergeItem& it : plan->items)
                    if (it.path == todo[i]->path)
                        for (const std::string& n : it.mods) mods.push_back(by_name.at(n));
                if (ctx.cancelled()) {
                    wrong[i] = make_error(ErrorCode::Cancelled, kMergedModName, "Cancelled.", "");
                    return;
                }
                Result<std::string> b = make_error(ErrorCode::IoError, todo[i]->path, "This PC does not have the memory to combine this file.", "Turn off one of the mods that change it.");
                try {
                    b = combine_pack(todo[i]->path, mods, loc_.game_usrdir);
                } catch (const std::bad_alloc&) {
                } catch (const std::length_error&) {
                }
                if (b.ok()) todo[i]->bytes = std::move(b.value());
                else wrong[i] = b.error();
            });
            for (const auto& w : wrong)
                if (w) return *w;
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
            ir.name = out.mod;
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
                auto next = order_set_enabled(ov->effective, out.mod, true);
                if (next.ok()) {
                    MoveSpec ms;
                    ms.kind = MoveSpec::Kind::Top;
                    auto moved = order_move(next.value(), out.mod, ms);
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
    if (failed) return *failed;
    return out;
}

}  // namespace desmm
