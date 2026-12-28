// SPDX-License-Identifier: MIT
// The catalog, updates, collections and header-art parts of the Backend over the real core.
#include <fstream>

#include "desmm/art.hpp"
#include "desmm/util.hpp"
#include "ui/backend_core.hpp"
#include "ui/catalog_rows.hpp"
#include "ui/platform_ui.hpp"

namespace fs = std::filesystem;

namespace desmm::ui {

namespace {

OpResult fail_result(const ErrorInfo& e) {
    OpResult r;
    r.ok = false;
    r.error = e;
    return r;
}

// A share file's contents or a code.
}  // namespace

bool CoreBackend::catalog_load(bool network, CatalogView& out, ErrorInfo& err) {
    Manager* m = mgr(&err);
    if (!m) return false;
    auto d = m->catalog_refresh(network);
    if (!d.ok()) {
        err = to_error(d.error());
        return false;
    }
    out = catalog_view_of(d.value());
    for (const auto& w : out.warnings) log("catalog: " + w);
    for (const auto& s : out.sources)
        if (!s.error.empty()) log("catalog source " + s.url + ": " + s.error);
    return true;
}

OpResult CoreBackend::install_catalog(const CatalogRequest& rq, const ProgressFn& progress, const std::atomic<bool>* cancel) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return fail_result(err);
    CatalogInstallRequest r;
    r.id = rq.id;
    r.variant = rq.variant;
    r.extras = rq.extras;
    r.options = rq.options;
    r.archive_variant = rq.archive_variant;
    r.allow_unverified = rq.allow_unverified;
    r.replace = rq.replace;
    r.with_requirements = rq.with_requirements;
    auto res = m->install_catalog(r, make_ctx(progress, cancel));
    if (!res.ok()) {
        OpResult out = to_result(Status(res.error()));
        out.related = res.error().related;
        return out;
    }
    OpResult out;
    if (res->status == CatalogInstallOutcome::Status::NeedsVariant) {
        out.needs_variant = true;
        for (const auto& v : res->needs_variant.variants) out.variants.push_back({v.index, v.label, v.files, v.bytes, v.kind == Kind::Look});
        out.name = res->needs_variant.suggested_name;
        waiting_archive_ = res->resume ? res->resume->archive : std::filesystem::path();
        return out;
    }
    out.names = res->names;
    out.notes = res->notes;
    for (const auto& i : res->installed) {
        out.warnings.insert(out.warnings.end(), i.warnings.begin(), i.warnings.end());
        for (const InstallNote& n : i.notes) out.install_notes.push_back({"note." + n.code, n.list});
    }
    auto_merge(m);
    // the mod itself is the last one that is not an extra: the names come requirements first, extras last
    const CatalogData cat = m->catalog_loaded();
    if (const CatalogEntry* e = cat.find(rq.id)) out.name = e->folder_name();
    else if (!out.names.empty()) out.name = out.names.back();
    for (const auto& i : res->installed)
        if (i.name == out.name) {
            out.enabled = i.enabled;
            out.queued = i.order_queued;
            if (i.info.problem != Problem::None) {
                out.problem = problem_code(i.info.problem);
                out.reason = i.info.reason;
            }
        }
    for (const auto& n : out.notes) log("note: " + n);
    log("installed from the catalog: " + rq.id);
    return out;
}

bool CoreBackend::check_updates(std::vector<UpdateRow>& out, ErrorInfo& err, bool include_nexus) {
    Manager* m = mgr(&err);
    if (!m) return false;
    auto r = m->check_updates({}, include_nexus);
    if (!r.ok()) {
        err = to_error(r.error());
        return false;
    }
    out.clear();
    for (const auto& u : r.value()) {
        UpdateRow row;
        row.name = u.name;
        row.installed = u.installed_version;
        row.latest = u.latest_version;
        row.notes = u.notes;
        row.url = u.release_url;
        row.error = u.error;
        row.available = u.update_available;
        row.ignored = u.ignored;
        row.digest_missing = u.digest_missing;
        row.nexus = u.source_kind == "nexus";
        out.push_back(std::move(row));
        if (!u.error.empty()) log("update check " + u.name + ": " + u.error);
    }
    return true;
}

bool CoreBackend::catalog_sources(std::vector<SourceCfgRow>& out, ErrorInfo& err) {
    Manager* m = mgr(&err);
    if (!m) return false;
    auto r = m->catalog_sources();
    if (!r.ok()) {
        err = to_error(r.error());
        return false;
    }
    out.clear();
    for (const auto& s : r.value()) out.push_back({s.url, s.enabled});
    return true;
}

OpResult CoreBackend::set_catalog_sources(const std::vector<SourceCfgRow>& sources) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return fail_result(err);
    std::vector<CatalogSourceCfg> v;
    for (const auto& s : sources) v.push_back({s.url, s.enabled});
    return to_result(m->set_catalog_sources(v));
}

OpResult CoreBackend::collection_export(const std::string& name, const std::string& author, ShareResult& out) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return fail_result(err);
    auto c = m->export_collection(name, author);
    if (!c.ok()) return to_result(Status(c.error()));
    out.code = collection_to_code(c.value());
    out.file_text = collection_to_file_text(c.value());
    out.mods = int(c->items.size());
    const std::filesystem::path list = m->where().manager_dir / "my-collections.txt";   // to know them when they are pasted back
    const auto known = desmm::read_text_file(list, 1u << 16);
    std::string keys = known.ok() ? known.value() : std::string();
    for (const std::string& k : collection_keys(out))
        if (keys.find(k) == std::string::npos) keys += k + "\n";
    if (keys.size() > 65 * 200) keys.erase(0, keys.size() - 65 * 200);
    (void)write_file_atomic(list, keys);
    return {};
}

bool CoreBackend::collection_plan(const std::string& text, PlanView& out, ErrorInfo& err) {
    Manager* m = mgr(&err);
    if (!m) return false;
    auto c = collection_from_any(text);
    if (!c.ok()) {
        err = to_error(c.error());
        return false;
    }
    auto p = m->plan_collection(c.value());
    if (!p.ok()) {
        err = to_error(p.error());
        return false;
    }
    out = PlanView{};
    out.name = p->collection.name;
    out.author = p->collection.author;
    out.to_install = int(p->to_install);
    out.text = collection_to_file_text(p->collection);
    const std::string key = collection_key(c.value());
    if (const auto made = desmm::read_text_file(m->where().manager_dir / "my-collections.txt", 1u << 16); made.ok()) out.mine = made->find(key) != std::string::npos;
    if (!out.mine)   // a code made before the list existed: the same as the one these mods give now
        if (const auto now = m->export_collection(c->name, c->author); now.ok()) {
            ShareResult s;
            s.code = collection_to_code(now.value());
            s.file_text = collection_to_file_text(now.value());
            for (const std::string& k : collection_keys(s)) out.mine = out.mine || k == key;
        }
    for (const auto& i : p->items) out.rows.push_back({i.item.id, i.name, i.state, i.item.version, i.installed_version, i.note, i.homepage});
    return true;
}

OpResult CoreBackend::collection_install(const std::string& text, bool allow_unverified, bool defer_nexus, const ProgressFn& progress, const std::atomic<bool>* cancel) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return fail_result(err);
    auto c = collection_from_any(text);
    if (!c.ok()) return to_result(Status(c.error()));
    auto r = m->install_collection(c.value(), allow_unverified, make_ctx(progress, cancel), defer_nexus);
    if (!r.ok()) {
        OpResult out = to_result(Status(r.error()));
        out.related = r.error().related;
        return out;
    }
    OpResult out;
    out.names = r->names;
    out.notes = r->notes;
    for (const NexusInstallRequest& n : r->needs_website) out.manual.push_back(nexus_ui_request(n));
    for (const auto& i : r->installed) {
        out.warnings.insert(out.warnings.end(), i.warnings.begin(), i.warnings.end());
        for (const InstallNote& n : i.notes) out.install_notes.push_back({"note." + n.code, n.list});
    }
    auto_merge(m);
    remember_collection(collection_to_file_text(c.value()));
    if (!out.names.empty()) out.name = out.names.front();
    log("installed a collection: " + c->name);
    return out;
}

OpResult CoreBackend::read_text_file(const std::string& path, std::string& out) {
    auto t = desmm::read_text_file(path_from_utf8(path), 4u << 20);
    if (!t.ok()) return to_result(Status(make_error(ErrorCode::IoError, path, "That file could not be read.", "Check that it is still there.")));
    out = std::move(t.value());
    return {};
}

OpResult CoreBackend::write_text_file(const std::string& path, const std::string& text) {
    auto st = write_file_atomic(path_from_utf8(path), text);
    if (!st.ok()) return to_result(Status(make_error(ErrorCode::IoError, path, "The file could not be saved there.", "Choose another folder.")));
    return {};
}

void CoreBackend::open_url(const std::string& url) {
    if (opt_.open_url) return opt_.open_url(url);
    ui::open_url(url);
}

bool CoreBackend::art_needed() {
    Manager* m = mgr(nullptr);
    if (!m) return false;
    const Locations& L = m->where();
    return !L.game_usrdir.empty() && !art::header_art_complete(L.manager_dir / "art");
}

OpResult CoreBackend::prepare_art(const ProgressFn& progress, const std::atomic<bool>* cancel, int* made) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return fail_result(err);
    const Locations& L = m->where();
    if (made) *made = 0;
    if (L.game_usrdir.empty()) return {};
    auto r = art::extract_header_art(L.game_usrdir, L.manager_dir / "art", make_ctx(progress, cancel));
    if (!r.ok()) return to_result(Status(r.error()));
    if (made) *made = r->made;
    log("header art: made " + std::to_string(r->made) + ", kept " + std::to_string(r->kept) + ", cleaned " + std::to_string(r->cleaned) + ", plain " + std::to_string(r->plain) + ", missing " + std::to_string(r->missing));
    return {};
}

}  // namespace desmm::ui
