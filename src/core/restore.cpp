// SPDX-License-Identifier: MIT
#include "desmm/merge.hpp"
#include "desmm/restore.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>

#include "desmm/json.hpp"
#include "desmm/load_order.hpp"
#include "desmm/sha256.hpp"
#include "desmm/util.hpp"
#include "desmm/write_plan.hpp"

namespace fs = std::filesystem;

namespace desmm {
namespace {

Diagnostic io_error(const std::string& subject, const std::string& what) {
    return make_error(ErrorCode::IoError, subject, what, "Check free disk space and that no program is using the mods folder, then try again.");
}

Json folders_json(const std::vector<TreeInfo>& v) {
    Json a = Json::array_();
    for (const TreeInfo& t : v) {
        Json j = Json::object_();
        j.set("name", t.name);
        j.set("tree_hash", t.tree_hash);
        j.set("files", t.files);
        j.set("bytes", t.bytes);
        a.push(std::move(j));
    }
    return a;
}

std::string point_to_json(const RestorePoint& p) {
    Json j = Json::object_();
    j.set("schema", 1);
    j.set("id", p.id);
    j.set("label", p.label);
    j.set("reason", p.reason);
    j.set("created", p.created);
    j.set("created_unix", p.created_unix);
    j.set("load_order_present", p.load_order_present);
    j.set("folders", folders_json(p.folders));
    Json d = Json::array_();
    for (const Displaced& x : p.displaced) {
        Json e = Json::object_();
        e.set("name", x.name);
        e.set("kind", x.kind);
        e.set("location", x.location);
        e.set("path", x.path);
        e.set("tree_hash", x.tree_hash);
        d.push(std::move(e));
    }
    j.set("displaced", std::move(d));
    return j.dump(2) + "\n";
}

Result<RestorePoint> point_from_json(const std::string& text) {
    auto parsed = Json::parse(text);
    if (!parsed.ok() || !parsed->is_object()) return make_error(ErrorCode::RestorePointNotFound, "meta.json", "A restore point's record is damaged.", "Delete that restore point.");
    RestorePoint p;
    p.id = parsed->str("id");
    p.label = parsed->str("label");
    p.reason = parsed->str("reason");
    p.created = parsed->str("created");
    p.created_unix = parsed->int_or("created_unix");
    p.load_order_present = parsed->bool_or("load_order_present");
    if (const Json* f = parsed->get("folders"); f && f->is_array())
        for (const Json& e : f->array) p.folders.push_back({e.str("name"), e.str("tree_hash"), size_t(e.int_or("files")), uint64_t(e.int_or("bytes"))});
    if (const Json* d = parsed->get("displaced"); d && d->is_array())
        for (const Json& e : d->array) p.displaced.push_back({e.str("name"), e.str("kind"), e.str("location"), e.str("path"), e.str("tree_hash")});
    return p;
}

}  // namespace

// ------------------------------------------------------------------------------------------------------ HashCache

HashCache::HashCache(fs::path cache_file) : file_(std::move(cache_file)) {
    auto text = read_text_file(file_, 64u << 20);
    if (!text.ok()) return;
    auto j = Json::parse(text.value(), 64u << 20);
    if (!j.ok() || !j->is_object()) return;
    for (const auto& [k, v] : j->object)
        if (v.is_object()) entries_[k] = Entry{v.str("sig"), v.str("hash"), size_t(v.int_or("files")), uint64_t(v.int_or("bytes"))};
}

void HashCache::save() {
    if (!dirty_) return;
    Json j = Json::object_();
    for (const auto& [k, e] : entries_) {
        Json v = Json::object_();
        v.set("sig", e.sig);
        v.set("hash", e.hash);
        v.set("files", e.files);
        v.set("bytes", e.bytes);
        j.set(k, std::move(v));
    }
    if (write_file_atomic(file_, j.dump(0)).ok()) dirty_ = false;
}

void HashCache::forget(const fs::path& folder) {
    if (entries_.erase(path_to_utf8(folder.lexically_normal())) > 0) dirty_ = true;
}

Result<TreeInfo> HashCache::tree(const fs::path& folder, const std::string& name, const OpContext& ctx) {
    struct F {
        std::string rel;
        uint64_t size;
        int64_t mtime;
        fs::path path;
    };
    std::vector<F> files;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(folder, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2)) continue;
        F f;
        f.path = it->path();
        f.rel = generic_relative(f.path, folder);
        f.size = it->file_size(e2);
        f.mtime = int64_t(it->last_write_time(e2).time_since_epoch().count());
        files.push_back(std::move(f));
    }
    if (ec) return io_error(name, "A mod folder could not be read.");
    std::sort(files.begin(), files.end(), [](const F& a, const F& b) { return a.rel < b.rel; });

    Sha256 sig;
    uint64_t bytes = 0;
    for (const F& f : files) {
        sig.update(f.rel);
        sig.update(std::string_view("\0", 1));
        sig.update(std::to_string(f.size));
        sig.update(std::string_view("\0", 1));
        sig.update(std::to_string(f.mtime));
        sig.update(std::string_view("\n"));
        bytes += f.size;
    }
    const std::string signature = sig.finish_hex();
    const std::string key = path_to_utf8(folder.lexically_normal());
    if (auto it = entries_.find(key); it != entries_.end() && it->second.sig == signature)
        return TreeInfo{name, it->second.hash, it->second.files, it->second.bytes};

    Sha256 tree;
    tree.update(std::string_view("desmm-tree-v1\n"));
    uint64_t done = 0;
    for (const F& f : files) {
        if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, name, "The operation was cancelled.");
        auto h = sha256_file(f.path);
        if (!h.ok()) return h.error();
        tree.update(f.rel);
        tree.update(std::string_view("\0", 1));
        tree.update(std::to_string(f.size));
        tree.update(std::string_view("\0", 1));
        tree.update(h.value());
        tree.update(std::string_view("\n"));
        done += f.size;
        ctx.report_step("snapshot", 0, 100, done, bytes, name);
    }
    TreeInfo info{name, tree.finish_hex(), files.size(), bytes};
    entries_[key] = Entry{signature, info.tree_hash, info.files, info.bytes};
    dirty_ = true;
    return info;
}

// ---------------------------------------------------------------------------------------------------- RestoreStore

RestoreStore::RestoreStore(fs::path manager_dir, fs::path mods_dir, HashCache& cache)
    : manager_(std::move(manager_dir)), mods_(std::move(mods_dir)), cache_(cache) {}

Status RestoreStore::save(const RestorePoint& p) { return write_file_atomic(point_dir(p.id) / "meta.json", point_to_json(p)); }

std::vector<RestorePoint> RestoreStore::list() const {
    std::vector<RestorePoint> out;
    for (const std::string& id : subfolder_names(restore_dir())) {
        auto text = read_text_file(restore_dir() / path_from_utf8(id) / "meta.json", 16u << 20);
        if (!text.ok()) continue;
        auto p = point_from_json(text.value());
        if (!p.ok()) continue;
        if (p->id != id) p->id = id;
        out.push_back(std::move(p.value()));
    }
    std::sort(out.begin(), out.end(), [](const RestorePoint& a, const RestorePoint& b) { return a.id < b.id; });
    return out;
}

Result<RestorePoint> RestoreStore::get(const std::string& id) const {
    if (id.empty() || id.find_first_of("/\\") != std::string::npos || id == "." || id == "..")
        return make_error(ErrorCode::RestorePointNotFound, id, "There is no restore point with that name.", "Pick one from the list.");
    auto text = read_text_file(point_dir(id) / "meta.json", 16u << 20);
    if (!text.ok()) return make_error(ErrorCode::RestorePointNotFound, id, "There is no restore point \"" + id + "\".", "Pick one from the list.");
    auto p = point_from_json(text.value());
    if (p.ok()) p->id = id;
    return p;
}

Status RestoreStore::remove(const std::string& id) {
    auto p = get(id);
    if (!p.ok()) return p.error();
    if (!remove_all_quiet(point_dir(id))) return io_error(id, "A restore point could not be deleted.");
    return ok_status();
}

Status RestoreStore::remove_chosen(const std::vector<std::string>& ids) {
    for (const std::string& id : ids) {
        auto p = get(id);
        if (!p.ok()) {
            if (p.error().code == ErrorCode::RestorePointNotFound) continue;   // already gone is what was asked for
            return p.error();
        }
        auto left = list();
        left.erase(std::remove_if(left.begin(), left.end(), [&](const RestorePoint& x) { return std::find(ids.begin(), ids.end(), x.id) != ids.end(); }), left.end());
        for (const Displaced& d : p->displaced) {
            // the newest point that needs it: the oldest ones are the first that prune() takes away
            auto heir = std::find_if(left.rbegin(), left.rend(), [&](const RestorePoint& x) {
                return std::any_of(x.folders.begin(), x.folders.end(), [&](const TreeInfo& f) { return f.name == d.name && f.tree_hash == d.tree_hash; });
            });
            std::error_code ec;
            const fs::path from = manager_ / path_from_utf8(d.path);
            if (heir == left.rend() || !path_inside(manager_, from) || !fs::is_directory(from, ec)) continue;
            // the record is a file anybody can edit: its name becomes a folder's only when it is one
            if (d.location == "restore" && !valid_mod_name(d.name))
                return make_error(ErrorCode::StateCorrupt, id, "This restore point's record names a folder that cannot exist. This point was not deleted.", "");
            Displaced moved = d;
            if (d.location == "restore") moved.path = "restore/" + heir->id + "/folders/from-" + id + "/" + d.name;
            const fs::path to = manager_ / path_from_utf8(moved.path);
            if (!path_inside(restore_dir(), to) && d.location == "restore")
                return make_error(ErrorCode::StateCorrupt, id, "This restore point's record leads outside the restore points. This point was not deleted.", "");
            heir->displaced.push_back(moved);
            if (auto st = save(*heir); !st.ok()) return st;   // recorded first: a record of a folder that is not there yet is ignored
            if (d.location != "restore") continue;            // it is in the trash: only the record moves
            fs::create_directories(to.parent_path(), ec);
            if (auto st = rename_retry(from, to); !st.ok()) return st;
        }
        if (auto st = remove(id); !st.ok()) return st;
    }
    return ok_status();
}

Result<RestorePoint> RestoreStore::create(const std::string& reason, const std::string& label, int64_t now, const OpContext& ctx) {
    RestorePoint p;
    p.reason = reason;
    p.label = label;
    p.created_unix = now;
    p.created = format_stamp(now);
    int n = 1;
    for (const std::string& existing : subfolder_names(restore_dir()))
        if (existing.compare(0, p.created.size(), p.created) == 0) ++n;
    char suffix[16];
    std::snprintf(suffix, sizeof suffix, "-%03d", n);
    p.id = p.created + suffix;

    std::error_code ec;
    const fs::path dir = point_dir(p.id);
    fs::create_directories(dir, ec);
    if (ec) return io_error(p.id, "The restore point's folder could not be created.");

    // the order file and the manager's records, as they are now
    const fs::path order_file = mods_ / kOrderFileName;
    if (fs::exists(order_file, ec)) {
        auto text = read_text_file(order_file, 8u << 20);
        if (text.ok()) {
            if (auto st = write_file_atomic(dir / "load_order.txt", text.value()); !st.ok()) return st.error();
            p.load_order_present = true;
        }
    }
    if (fs::exists(state_file(), ec)) {
        auto text = read_text_file(state_file(), 64u << 20);
        if (text.ok()) write_file_atomic(dir / "state.json", text.value());
    }
    const auto names = subfolder_names(mods_);
    for (size_t i = 0; i < names.size(); ++i) {
        if (ctx.cancelled()) {
            remove_all_quiet(dir);
            return make_error(ErrorCode::Cancelled, p.id, "The operation was cancelled.");
        }
        auto t = cache_.tree(mods_ / path_from_utf8(names[i]), names[i], {});
        if (!t.ok()) {
            remove_all_quiet(dir);
            return t.error();
        }
        p.folders.push_back(t.value());
        ctx.report_step("snapshot", 0, 100, i + 1, names.size(), names[i]);
    }
    if (names.empty()) ctx.report_step("snapshot", 0, 100, 1, 1);
    cache_.save();
    if (auto st = save(p); !st.ok()) {
        remove_all_quiet(dir);
        return st.error();
    }
    return p;
}

Status RestoreStore::displace(RestorePoint& p, const std::string& name, const std::string& kind, const fs::path& from) {
    auto t = cache_.tree(from, name, {});
    if (!t.ok()) return t.error();
    const fs::path dest = point_dir(p.id) / "folders" / path_from_utf8(name);
    std::error_code ec;
    fs::create_directories(dest.parent_path(), ec);
    if (fs::exists(dest, ec)) return make_error(ErrorCode::AlreadyExists, name, "A restore point already holds a folder with that name.", "");
    if (auto st = rename_retry(from, dest); !st.ok()) return st;
    cache_.forget(from);
    p.displaced.push_back({name, kind, "restore", "restore/" + p.id + "/folders/" + name, t->tree_hash});
    return save(p);
}

Status RestoreStore::record_trashed(RestorePoint& p, const std::string& name, const fs::path& trash_folder_path, const std::string& tree_hash) {
    p.displaced.push_back({name, "removed", "trash", "trash/" + path_to_utf8(trash_folder_path.filename()), tree_hash});
    return save(p);
}

size_t RestoreStore::prune(const RestoreLimits& limits, int64_t now) {
    auto pts = list();
    size_t removed = 0;
    while (pts.size() > 1) {
        const RestorePoint& oldest = pts.front();
        const bool too_many = pts.size() > limits.max_count;
        const bool too_old = limits.max_age_days > 0 && now - oldest.created_unix > int64_t(limits.max_age_days) * 86400;
        if (!too_many && !too_old) break;
        if (remove_all_quiet(point_dir(oldest.id))) ++removed;
        pts.erase(pts.begin());
    }
    return removed;
}

Result<fs::path> RestoreStore::find_source(const std::string& name, const std::string& hash) const {
    std::error_code ec;
    for (const RestorePoint& p : list())
        for (const Displaced& d : p.displaced)
            if (d.name == name && d.tree_hash == hash && fs::is_directory(manager_ / path_from_utf8(d.path), ec)) return manager_ / path_from_utf8(d.path);
    return make_error(ErrorCode::RestoreSourceMissing, name, "A copy of \"" + name + "\" from that moment is no longer stored.", "");
}

Result<RestoreReport> RestoreStore::apply(const std::string& id, int64_t now, const OpContext& ctx) {
    auto pr = get(id);
    if (!pr.ok()) return pr.error();
    const RestorePoint P = pr.value();
    std::error_code ec;

    // --- plan: where does every folder of the point come from? (nothing is touched yet) ---
    std::map<std::string, TreeInfo> current;
    for (const std::string& n : subfolder_names(mods_)) {
        auto t = cache_.tree(mods_ / path_from_utf8(n), n, {});
        if (!t.ok()) return t.error();
        current[n] = t.value();
    }
    struct Need {
        TreeInfo want;
        fs::path source;   // empty = already in place
    };
    std::vector<Need> needs;
    std::vector<std::string> missing;
    RestoreReport rep;
    rep.restored_id = id;
    for (const TreeInfo& w : P.folders) {
        auto c = current.find(w.name);
        if (c != current.end() && c->second.tree_hash == w.tree_hash) {
            rep.kept.push_back(w.name);
            continue;
        }
        auto src = find_source(w.name, w.tree_hash);
        if (!src.ok()) {
            if (w.name == kMergedModName) continue;   // made from the other mods: built again, not restored
            missing.push_back(w.name);
            continue;
        }
        // the names and places in a point's file are checked like a package's before anything is moved
        if (!path_inside(manager_, src.value()))
            return make_error(ErrorCode::ArchiveUnsafePath, w.name, "Nothing was restored: this restore point names a folder outside the manager's own.", "Pick another restore point.");
        if (auto st = check_mod_write({mods_, {manager_}}, w.name, src.value()); !st.ok()) return st.error();
        needs.push_back({w, src.value()});
    }
    if (!missing.empty()) {
        std::string list;
        for (const std::string& m : missing) list += (list.empty() ? "" : ", ") + m;
        return make_error(ErrorCode::RestoreSourceMissing, id,
                          "This restore point cannot be rebuilt: no stored copy of " + list + " from that moment (a removed mod's copy is kept for 7 days, and old restore points are cleaned up).",
                          "Pick a newer restore point, or install the missing mod again.", missing);
    }

    // --- the undo point, then the changes ---
    auto undo = create("restore", "Before restoring \"" + P.label + "\"", now, ctx);
    if (!undo.ok()) return undo.error();
    RestorePoint U = undo.value();
    rep.undo_id = U.id;

    std::map<std::string, bool> wanted;
    for (const TreeInfo& w : P.folders) wanted[w.name] = true;
    for (const auto& [name, info] : current) {
        const bool in_point = wanted.count(name) != 0;
        bool same = false;
        if (in_point)
            for (const TreeInfo& w : P.folders)
                if (w.name == name && w.tree_hash == info.tree_hash) same = true;
        if (same) continue;
        if (auto st = displace(U, name, in_point ? "replaced" : "removed", mods_ / path_from_utf8(name)); !st.ok()) return st.error();
        if (!in_point) rep.set_aside.push_back(name);
    }
    for (const Need& n : needs) {
        if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, id, "The restore was cancelled part way. Use the undo point \"" + U.id + "\" to return to where you were.");
        const fs::path dest = mods_ / path_from_utf8(n.want.name);
        if (auto st = rename_retry(n.source, dest); !st.ok()) return st.error();
        cache_.forget(n.source);
        // the point that held it no longer does
        const std::string src_rel = generic_relative(n.source, manager_);
        for (RestorePoint holder : list()) {
            auto it = std::remove_if(holder.displaced.begin(), holder.displaced.end(), [&](const Displaced& d) { return d.path == src_rel && d.name == n.want.name; });
            if (it != holder.displaced.end()) {
                holder.displaced.erase(it, holder.displaced.end());
                save(holder);
            }
        }
        rep.restored.push_back(n.want.name);
        ctx.report_step("restore", 0, 100, rep.restored.size(), needs.size(), n.want.name);
    }
    for (const TreeInfo& w : P.folders)
        if (std::find(rep.kept.begin(), rep.kept.end(), w.name) == rep.kept.end() && std::find(rep.restored.begin(), rep.restored.end(), w.name) == rep.restored.end())
            rep.restored.push_back(w.name);

    // the order file and the records, as they were
    const fs::path order_file = mods_ / kOrderFileName;
    if (P.load_order_present) {
        auto text = read_text_file(point_dir(id) / "load_order.txt", 8u << 20);
        if (!text.ok()) return text.error();
        if (auto st = write_order_text(mods_, text.value()); !st.ok()) return st.error();
    } else {
        fs::remove(order_file, ec);
    }
    if (fs::exists(point_dir(id) / "state.json", ec)) {
        auto text = read_text_file(point_dir(id) / "state.json", 64u << 20);
        if (text.ok()) write_file_atomic(state_file(), text.value());
    }
    cache_.save();
    return rep;
}

// ------------------------------------------------------------------------------------------------------------ trash

Result<fs::path> trash_folder(const fs::path& manager_dir, const fs::path& folder, const std::string& name, int64_t now) {
    std::error_code ec;
    const fs::path dir = manager_dir / "trash";
    fs::create_directories(dir, ec);
    fs::path dest;
    for (int64_t t = now;; ++t) {
        dest = dir / path_from_utf8(name + "-" + format_stamp(t));
        if (!fs::exists(dest, ec)) break;
    }
    if (auto st = rename_retry(folder, dest); !st.ok()) return st.error();
    return dest;
}

size_t purge_trash(const fs::path& manager_dir, int64_t now, int days) {
    size_t n = 0;
    for (const std::string& name : subfolder_names(manager_dir / "trash")) {
        if (name.size() < 17) continue;
        auto ts = parse_stamp(std::string_view(name).substr(name.size() - 15));
        if (!ts) continue;
        if (now - *ts > int64_t(days) * 86400 && remove_all_quiet(manager_dir / "trash" / path_from_utf8(name))) ++n;
    }
    return n;
}

}  // namespace desmm
