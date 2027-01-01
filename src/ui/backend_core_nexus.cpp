// SPDX-License-Identifier: MIT
// The Nexus Mods parts of the Backend over the real core (docs/nexus.md). Nothing here logs a key, a signed download link or
// an nxm key; the log gets only what happened ("signed in as ...", "installed ...").
#include <algorithm>

#include "desmm/nexus_oauth.hpp"
#include "desmm/nexus.hpp"
#include "desmm/util.hpp"
#include "ui/backend_core.hpp"
#include "ui/catalog_rows.hpp"
#include "ui/nexus_flow.hpp"
#include "ui/platform_ui.hpp"

namespace fs = std::filesystem;

namespace desmm::ui {

namespace {

OpResult fail_with(const ErrorInfo& e) {
    OpResult r;
    r.ok = false;
    r.error = e;
    return r;
}

uint32_t swatch_of(const std::string& name) {
    uint32_t h = 2166136261u;
    for (unsigned char c : name) h = (h ^ c) * 16777619u;
    return 0x1a1a1a + (h & 0x3f3f3f);
}

std::string no_tabs(std::string s) {
    for (char& c : s)
        if (c == '\t') c = ' ';
    return s;
}

// Nexus's category names to the window's
std::string category_of(const std::string& nexus_name) {
    const std::string n = ascii_lower(nexus_name);
    auto has = [&](const char* w) { return n.find(w) != std::string::npos; };
    if (has("language") || has("translation")) return "language";
    if (has("visual") || has("graphic") || has("texture") || has("model") || has("animation") || has("audio") || has("sound") || has("user interface") || has("music")) return "visual";
    if (has("fix") || has("patch") || has("bug") || has("utilit") || has("tool")) return "fixes";
    if (has("gameplay") || has("difficulty") || has("balance") || has("weapon") || has("armor") || has("item") || has("magic") || has("character") || has("enemy") || has("cheat")) return "gameplay";
    return "other";
}

CatalogRow row_of(const NexusModSummary& s) {
    CatalogRow r;
    r.id = "nexus-" + std::to_string(s.mod_id);
    r.nexus_mod_id = s.mod_id;
    r.name = s.name;
    r.author = s.author;
    r.description = no_tabs(s.summary);
    r.category = category_of(s.category);
    r.page_url = nexus_mod_page(s.mod_id);
    r.homepage = r.page_url;
    r.version = s.version;
    r.updated = s.updated_at;
    r.created = s.created_at;
    r.kind = "nexus";
    r.source = "Nexus";
    r.online = "unknown";
    r.size = s.size_kb * 1024;
    r.downloads = s.downloads;
    r.installable = true;
    r.thumb_url = s.thumbnail_url;
    r.supports_manager = s.supports_manager;
    r.folder_name = sanitize_mod_name(s.name);
    r.swatch = swatch_of(s.name);
    return r;
}

std::string cut_text(const std::string& s, size_t n) {
    if (s.size() <= n) return s;
    std::string o = s.substr(0, n);
    while (!o.empty() && (static_cast<unsigned char>(o.back()) & 0xC0) == 0x80) o.pop_back();
    return o + "...";
}

NexusInstallRequest request_of(const NexusInstallUi& rq) {
    NexusInstallRequest r;
    r.mod_id = rq.mod_id;
    r.mod_name = rq.mod_name;
    r.replace = rq.replace;
    r.enable = rq.enable;
    r.archive_variant = rq.archive_variant;
    r.archive_variant_label = rq.variant_label;
    if (rq.main_file > 0) {
        NexusFilePick p;
        p.file_id = rq.main_file;
        p.folder = rq.main_folder;
        p.label = rq.main_label;
        r.files.push_back(p);
    }
    for (size_t i = 0; i < rq.extra_files.size(); ++i) {
        NexusFilePick p;
        p.file_id = rq.extra_files[i];
        p.extra = true;
        if (i < rq.extra_labels.size()) p.label = rq.extra_labels[i];
        if (i < rq.extra_folders.size()) p.folder = rq.extra_folders[i];
        r.files.push_back(p);
    }
    return r;
}

}  // namespace

NexusInstallUi nexus_ui_request(const NexusInstallRequest& n) {
    NexusInstallUi u;
    u.mod_id = n.mod_id;
    u.mod_name = n.mod_name;
    u.enable = n.enable;
    u.replace = n.replace;
    u.archive_variant = n.archive_variant;
    u.variant_label = n.archive_variant_label;
    for (const NexusFilePick& p : n.files) {
        if (!p.extra) {
            u.main_file = p.file_id;
            u.main_folder = p.folder;
            u.main_label = p.label;
        } else {
            u.extra_files.push_back(p.file_id);
            u.extra_labels.push_back(p.label);
            u.extra_folders.push_back(p.folder);
        }
    }
    return u;
}

NexusAccount CoreBackend::account_of(Manager* m) {
    NexusAccount a;
    auto st = m->nexus_status();
    if (st.ok()) {
        a.signed_in = st->signed_in;
        a.user_known = st->user_known;
        a.name = st->user.name;
        if (!a.name.empty()) {
            std::lock_guard<std::mutex> l(secret_mu_);
            account_names_.insert(a.name);
        }
        a.premium = st->user.premium;
        a.supporter = st->user.supporter;
        a.sso_available = st->sso_available;
        a.hourly_remaining = st->rate.hourly_remaining;
        a.hourly_limit = st->rate.hourly_limit;
    }
#ifdef _WIN32
    a.handler_supported = !opt_.exe_path.empty();
    if (a.handler_supported) {
        const NxmRegistration reg = NxmProtocol(opt_.nxm_root).query(opt_.exe_path);
        a.handler_registered = reg.registered;
        a.handler_ours = reg.ours;
        if (reg.registered && !reg.ours) a.handler_other = reg.command;
    }
#endif
    return a;
}

NexusAccount CoreBackend::nexus_account() {
    Manager* m = mgr(nullptr);
    if (!m) return {};
    return account_of(m);
}

OpResult CoreBackend::nexus_refresh_account(NexusAccount& out) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return fail_with(err);
    auto st = m->nexus_refresh_user();
    out = account_of(m);
    if (!st.ok()) return to_result(Status(st.error()));
    return {};
}

OpResult CoreBackend::nexus_sign_in(const std::string& key, NexusAccount& out) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return fail_with(err);
    auto st = m->nexus_sign_in(key);   // the key goes nowhere but into the request header and the DPAPI file
    out = account_of(m);
    if (!st.ok()) return to_result(Status(st.error()));
    log("signed in to Nexus" + std::string(out.premium ? " (Premium)" : ""));
    return {};
}

OpResult CoreBackend::nexus_sign_in_sso(const std::atomic<bool>* cancel, NexusAccount& out) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return fail_with(err);
    OpContext ctx;
    ctx.cancel = cancel;
    NexusOAuthLogin how;
    how.open_browser = [this](const std::string& url) { open_url(url); };
    how.page_ok = opt_.signin_page_ok;
    how.page_denied = opt_.signin_page_denied;
    auto st = m->nexus_sign_in_sso(how, ctx);
    out = account_of(m);
    if (!st.ok()) return to_result(Status(st.error()));
    log("signed in to Nexus through the website");
    return {};
}

OpResult CoreBackend::nexus_sign_out(NexusAccount& out) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return fail_with(err);
    auto st = m->nexus_sign_out();
    out = account_of(m);
    if (!st.ok()) return to_result(st);
    log("signed out of Nexus");
    return {};
}

OpResult CoreBackend::nexus_set_handler(bool on, NexusAccount& out) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return fail_with(err);
    if (opt_.exe_path.empty()) return to_result(Status(make_error(ErrorCode::Unsupported, "nxm", "This program cannot take over Nexus links here.", "")));
    NxmProtocol p(opt_.nxm_root);
    const fs::path saved = m->where().manager_dir / "nxm-previous.json";
    Status st = ok_status();
    if (on) {
        // another program's handler (Mod Organizer 2, Vortex...) is saved in full BEFORE ours is written, and given back on "off"
        NxmPrevious prev;
        st = p.register_for(opt_.exe_path, &prev);
        if (st.ok() && prev.existed) {
            std::error_code ec;
            fs::create_directories(saved.parent_path(), ec);
            if (auto w = write_file_atomic(saved, prev.to_json()); !w.ok()) {
                (void)p.restore(opt_.exe_path, prev);   // could not keep it: put it back and do not switch
                st = w;
            }
        }
    } else {
        std::error_code ec;
        auto text = fs::exists(saved, ec) ? desmm::read_text_file(saved, 1u << 16) : Result<std::string>(std::string());
        auto prev = text.ok() && !text.value().empty() ? NxmPrevious::from_json(text.value()) : Result<NxmPrevious>(NxmPrevious{});
        if (!prev.ok()) st = prev.error();
        else st = p.restore(opt_.exe_path, prev.value());   // nothing before: removes our key; someone else took over: changes nothing
        if (st.ok() || st.error().code == ErrorCode::AlreadyExists) fs::remove(saved, ec);
    }
    out = account_of(m);
    if (!st.ok()) return to_result(st);
    log(on ? "this program now handles nxm links (current Windows user only)" : "this program no longer handles nxm links");
    return {};
}

bool CoreBackend::nexus_search(const NexusQuery& q, NexusPage& out, ErrorInfo& err) {
    Manager* m = mgr(&err);
    if (!m) return false;
    NexusSearchQuery nq;
    nq.text = q.text;
    nq.sort = q.sort == "recent" ? "new" : q.sort == "updated" ? "updated" : "downloads";
    nq.page = q.page;
    auto r = m->nexus_search(nq);
    if (!r.ok()) {
        err = to_error(r.error());
        log("nexus search failed: " + r.error().message);
        return false;
    }
    out = NexusPage{};
    out.page = r->page;
    out.total = r->total;
    out.stale = r->stale;
    for (const auto& s : r->mods) out.rows.push_back(row_of(s));
    return true;
}

bool CoreBackend::nexus_detail(int64_t mod_id, NexusDetail& out, ErrorInfo& err) {
    Manager* m = mgr(&err);
    if (!m) return false;
    auto d = m->nexus_mod(mod_id);
    if (!d.ok()) {
        err = to_error(d.error());
        return false;
    }
    CatalogRow r = row_of(d->info);
    r.description.clear();   // the summary comes from the search; the page's own text is the long one
    r.details = no_tabs(cut_text(d->description, 1800));
    r.detail_loaded = true;
    r.supports_manager = d->info.supports_manager;
    r.thumb_url = d->info.thumbnail_url;
    r.size = 0;
    out.row = r;
    if (!m->nexus_status()->signed_in) {
        out.row.files_note = "signin";
        return true;
    }
    auto files = m->nexus_files(mod_id);
    if (!files.ok()) {
        out.row.files_note = files.error().code == ErrorCode::NexusSignInRequired ? "signin" : "error: " + files.error().message;
        return true;
    }
    // main files are the choices; the rest worth showing are extras. Old versions and archived files are the author's
    // history, not something to install.
    std::vector<const NexusFile*> mains, extras;
    for (const NexusFile& f : files->files) {
        if (f.category == "main") mains.push_back(&f);
        else if (f.category == "update" || f.category == "optional" || f.category == "miscellaneous") extras.push_back(&f);
    }
    if (mains.empty() && !extras.empty()) {   // a page with only update files: those are the choices
        for (const NexusFile* f : extras)
            if (f->category == "update") mains.push_back(f);
        extras.erase(std::remove_if(extras.begin(), extras.end(), [](const NexusFile* f) { return f->category == "update"; }), extras.end());
    }
    auto add = [&](const NexusFile* f, bool optional) {
        CatalogVariantRow v;
        v.id = "f" + std::to_string(f->file_id);
        v.file_id = f->file_id;
        v.label = no_tabs(f->name.empty() ? f->file_name : f->name);
        v.description = no_tabs(cut_text(f->description, 160));
        v.size = f->size_bytes;
        v.recommended = f->primary && !optional;
        v.optional = optional;
        v.file_name = f->file_name;
        v.version = f->version;
        v.unsupported = !f->can_open;
        out.row.variants.push_back(std::move(v));
    };
    for (const NexusFile* f : mains) add(f, false);
    for (const NexusFile* f : extras) add(f, true);
    for (const auto& v : out.row.variants)
        if (!v.optional && v.recommended) out.row.size = v.size;
    if (out.row.size == 0)
        for (const auto& v : out.row.variants)
            if (!v.optional && out.row.size == 0) out.row.size = v.size;
    if (out.row.version.empty() && !mains.empty()) out.row.version = mains.front()->version;
    return true;
}

std::string CoreBackend::nexus_thumb(const std::string& url) {
    Manager* m = mgr(nullptr);
    if (!m || url.empty()) return {};
    auto p = m->nexus_thumbnail(url);
    if (!p.ok()) return {};
    return path_to_utf8(p->filename());
}

bool CoreBackend::mod_media(int64_t nexus_id, const std::string& repo, std::vector<MediaRow>& out) {
    Manager* m = mgr(nullptr);
    if (!m) return false;
    auto items = m->mod_media(nexus_id, repo);
    if (!items.ok()) return false;
    for (const MediaItem& i : items.value()) out.push_back({i.video, i.thumb_url, i.full_url, i.title, i.video_id, {}, {}});
    return true;
}

bool CoreBackend::github_page(const std::string& catalog_id, CatalogRow& row) {
    Manager* m = mgr(nullptr);
    if (!m) return false;
    const CatalogData cat = m->catalog_loaded();
    const CatalogEntry* e = cat.find(catalog_id);
    if (!e || e->source.repo.empty()) return false;
    auto p = m->github_page(e->source.repo, e->source.asset);
    if (!p.ok()) return false;
    if (!e->fully_locked()) {   // locked: the card says the approved version, not the newest on the page
        row.version = p->version;
        row.updated = p->updated;
        row.size = p->size;
    }
    row.downloads = p->downloads;
    row.details = both_languages(p->text);
    return true;
}

std::string CoreBackend::thumb_dir() {
    Manager* m = mgr(nullptr);
    if (!m) return {};
    return path_to_utf8(m->where().manager_dir / "cache" / "nexus" / "thumbs");
}

OpResult CoreBackend::install_nexus(const NexusInstallUi& rq, const ProgressFn& progress, const std::atomic<bool>* cancel) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return fail_with(err);
    const NexusInstallRequest r = request_of(rq);
    auto res = m->install_nexus(r, make_ctx(progress, cancel));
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
        choice_ = res->resume;
        waiting_archive_ = res->resume ? res->resume->archive : std::filesystem::path();
        out.can_resume = choice_.has_value();
        return out;
    }
    out.names = res->names;
    out.notes = res->notes;
    for (const auto& i : res->installed) out.warnings.insert(out.warnings.end(), i.warnings.begin(), i.warnings.end());
    auto_merge(m);
    if (!out.names.empty()) out.name = out.names.front();
    for (const auto& i : res->installed)
        if (i.name == out.name) {
            out.enabled = i.enabled;
            out.queued = i.order_queued;
            if (i.info.problem != Problem::None) {
                out.problem = problem_code(i.info.problem);
                out.reason = i.info.reason;
            }
        }
    log("installed from Nexus: mod " + std::to_string(rq.mod_id));
    return out;
}

RequirementQueue* CoreBackend::manual_queue() {
    Manager* m = mgr(nullptr);
    if (!m) return nullptr;
    const std::string downloads = downloads_dir();
    std::lock_guard<std::mutex> l(mu_);
    if (!queue_) {
        QueueOptions o;
        o.downloads_dir = path_from_utf8(downloads);   // "Open in my browser" saves there; only watched while a file is awaited
        queue_ = std::make_unique<RequirementQueue>(*m, std::move(o));   // the window (or its fallback) opens the pages
    }
    return queue_.get();
}

std::string CoreBackend::manual_dir() {
    Manager* m = mgr(nullptr);
    return m ? path_to_utf8(m->where().manager_dir) : std::string();
}

OpResult CoreBackend::queue_manual(const std::vector<NexusInstallUi>& requests, const std::string& collection, const ProgressFn& progress, const std::atomic<bool>* cancel) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    RequirementQueue* q = manual_queue();
    if (!m || !q) return fail_with(err);
    std::vector<NexusInstallRequest> wanted;
    for (const NexusInstallUi& u : requests) wanted.push_back(request_of(u));
    std::set<int64_t> skip;   // "only this mod": what it needs stays out of the queue
    std::vector<int64_t> alone;
    for (const NexusInstallUi& u : requests)
        if (u.only_this) alone.push_back(u.mod_id);
    if (!alone.empty())
        if (auto plan = m->plan_requirements(alone); plan.ok())   // together: one mod of a collection may be what another needs
            for (const PlanEntry& e : plan->steps)
                if (!e.is_main) skip.insert(e.mod_id);
    if (auto st = queue_manual_downloads(*m, *q, std::move(wanted), collection, skip); !st.ok()) return to_result(st);
    (void)q->run(make_ctx(progress, cancel));   // whatever the API does serve is installed here
    auto_merge(m);
    return {};
}

OpResult CoreBackend::nexus_link_preview(const std::string& link, NxmPreview& out) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return fail_with(err);
    auto parsed = parse_nxm_link(link);
    if (!parsed.ok()) return to_result(Status(parsed.error()));
    auto res = m->preview_nexus_link(parsed.value());
    if (!res.ok()) {
        OpResult bad = to_result(Status(res.error()));
        bad.related = res.error().related;
        return bad;
    }
    out = {res->mod_name, res->file_name, res->version, res->replaces};
    return {};
}

OpResult CoreBackend::install_nexus_link(const std::string& link, const ProgressFn& progress, const std::atomic<bool>* cancel) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return fail_with(err);
    auto parsed = parse_nxm_link(link);
    if (!parsed.ok()) return to_result(Status(parsed.error()));
    auto res = m->install_nexus_link(parsed.value(), make_ctx(progress, cancel));   // the link's key is used once, not logged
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
        choice_ = res->resume;
        waiting_archive_ = res->resume ? res->resume->archive : std::filesystem::path();
        out.can_resume = choice_.has_value();
        return out;
    }
    out.names = res->names;
    for (const auto& i : res->installed) out.warnings.insert(out.warnings.end(), i.warnings.begin(), i.warnings.end());
    auto_merge(m);
    if (!out.names.empty()) out.name = out.names.front();
    for (const auto& i : res->installed)
        if (i.name == out.name) {
            out.enabled = i.enabled;
            out.queued = i.order_queued;
            if (i.info.problem != Problem::None) {
                out.problem = problem_code(i.info.problem);
                out.reason = i.info.reason;
            }
        }
    log("installed from a Nexus download link: mod " + std::to_string(parsed->mod_id));
    return out;
}

bool CoreBackend::discard_download() {
    choice_.reset();
    const std::filesystem::path file = std::exchange(waiting_archive_, {}).lexically_normal();
    Manager* m = mgr(nullptr);
    if (!m || file.empty()) return false;
    const std::string cache = path_to_utf8((m->where().manager_dir / "cache" / "").lexically_normal()), at = path_to_utf8(file);
    if (at.compare(0, cache.size(), cache) != 0) return false;   // the player's own file is never touched
    std::error_code ec;
    return std::filesystem::remove(file, ec);
}

OpResult CoreBackend::install_choice(int variant, const ProgressFn& progress, const std::atomic<bool>* cancel) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return fail_with(err);
    if (!choice_) return to_result(Status(make_error(ErrorCode::NotFound, "", "There is no install waiting for a version.", "Install the mod again.")));
    InstallRequest rq = *choice_;
    rq.variant = variant;
    auto res = m->install_archive(rq, make_ctx(progress, cancel));
    if (!res.ok()) return to_result(Status(res.error()));
    choice_.reset();
    log("installed " + res->name + ", version " + std::to_string(variant));
    auto_merge(m);
    OpResult out;
    out.name = res->name;
    out.names = {res->name};
    out.enabled = res->enabled;
    out.queued = res->order_queued;
    out.profile_active = res->profile_active;
    out.warnings = res->warnings;
    for (const InstallNote& n : res->notes) out.install_notes.push_back({"note." + n.code, n.list});
    if (res->info.problem != Problem::None) {
        out.problem = problem_code(res->info.problem);
        out.reason = res->info.reason;
    }
    return out;
}

OpResult CoreBackend::nexus_link_mod(const std::string& name, const std::string& page) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return fail_with(err);
    auto id = parse_nexus_mod_url(page);
    if (!id)
        return to_result(Status(make_error(ErrorCode::InvalidArgument, "nexus", "That is not the address of a Demon's Souls mod page on Nexus.",
                                           "Paste the address from the browser, like nexusmods.com/demonssouls/mods/91.")));
    auto r = m->link_nexus(name, *id, 0);
    if (!r.ok()) {
        OpResult out = to_result(Status(r.error()));
        out.related = r.error().related;
        return out;
    }
    log("linked \"" + name + "\" to its Nexus page");
    OpResult out;
    out.name = name;
    out.notes = {r->file_name, r->version};
    return out;
}

int64_t CoreBackend::nexus_guess(const std::string& name) {
    Manager* m = mgr(nullptr);
    return m ? m->nexus_guess_mod(name) : 0;
}

std::vector<std::string> CoreBackend::take_nxm_links() {
    return opt_.inbox ? opt_.inbox->drain() : std::vector<std::string>{};
}

}  // namespace desmm::ui
