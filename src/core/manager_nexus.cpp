// SPDX-License-Identifier: MIT
// The Nexus side of the manager: signing in, browsing, installing a Nexus file (through the API for Premium accounts and
// through the nxm link for free ones), linking a hand-downloaded mod to its page. See docs/nexus.md.
#include <algorithm>
#include <cctype>
#include <chrono>

#include "desmm/browser_profile.hpp"
#include "desmm/manager.hpp"
#include "desmm/nexus_oauth.hpp"
#include "desmm/sha256.hpp"
#include "desmm/updates.hpp"
#include "desmm/util.hpp"
#include "desmm/version.hpp"

namespace fs = std::filesystem;

namespace desmm {

namespace {

std::string nexus_catalog_id(int64_t mod_id) { return "nexus-" + std::to_string(mod_id); }

std::string clip_name(std::string s, size_t n) {
    if (s.size() <= n) return s;
    s.resize(n);
    while (!s.empty() && (static_cast<unsigned char>(s.back()) & 0xC0) == 0x80) s.pop_back();
    return s;
}

}  // namespace

// ------------------------------------------------------------------------------------------------------------- the client

NexusClient* Manager::nexus_client_unlocked() {
    if (owned_nexus_) return owned_nexus_.get();
    IKeyStore* keys = opt_.nexus_keys;
    if (!keys) {
        owned_keys_ = std::make_unique<DpapiKeyStore>(loc_.manager_dir / "nexus.key");
        keys = owned_keys_.get();
    }
    NexusClientOptions o;
    o.http = http();
    o.keys = keys;
    if (opt_.nexus_oauth.usable()) {
        IKeyStore* sessions = opt_.nexus_sessions;
        if (!sessions) {
            owned_sessions_ = std::make_unique<DpapiKeyStore>(loc_.manager_dir / "nexus.session");
            sessions = owned_sessions_.get();
        }
        o.sessions = sessions;
        o.oauth = opt_.nexus_oauth;
    }
    if (opt_.nexus_cache) o.cache_dir = loc_.manager_dir / "cache" / "nexus";
    o.app_version = opt_.app_version;
    o.url_policy = opt_.url_policy;
    o.clock = opt_.clock;
    o.sleep = opt_.nexus_sleep;
    owned_nexus_ = std::make_unique<NexusClient>(std::move(o));
    return owned_nexus_.get();
}

INexusSource* Manager::nexus_unlocked() {
    if (opt_.nexus) return opt_.nexus;
    return nexus_client_unlocked();
}

Result<NexusStatus> Manager::nexus_status() {
    std::lock_guard<std::mutex> lock(mu_);
    NexusStatus s;
    INexusSource* src = nexus_unlocked();
    s.signed_in = src->available();
    s.sso_available = opt_.nexus_oauth.usable();
    if (!opt_.nexus) {
        NexusClient* c = nexus_client_unlocked();
        s.rate = c->rate();
        if (auto u = c->user(); u && s.signed_in) {
            s.user_known = true;
            s.user = *u;
        }
    }
    return s;
}

Result<NexusStatus> Manager::nexus_refresh_user() {
    INexusSource* src = nullptr;
    {
        std::lock_guard<std::mutex> lock(mu_);
        src = nexus_unlocked();
    }
    if (!src->available()) return nexus_status();
    auto u = src->validate();   // the network is used without the manager's lock
    if (!u.ok()) return u.error();
    return nexus_status();
}

Result<NexusStatus> Manager::nexus_sign_in(const std::string& key) {
    NexusClient* c = nullptr;
    {
        std::lock_guard<std::mutex> lock(mu_);
        c = nexus_client_unlocked();
    }
    auto u = c->sign_in(key);
    if (!u.ok()) return u.error();
    return nexus_status();
}

Result<NexusStatus> Manager::nexus_sign_in_sso(const NexusOAuthLogin& how, const OpContext& ctx) {
    NexusClient* c = nullptr;
    NexusOAuthLogin o = how;
    {
        std::lock_guard<std::mutex> lock(mu_);
        c = nexus_client_unlocked();
        o.app_version = opt_.app_version;
        if (!o.clock) o.clock = opt_.clock;
    }
    o.cancel = ctx.cancel;
    if (!http()) return make_error(ErrorCode::NetworkError, "nexus", "This build has no way to reach the internet.", "");
    auto s = nexus_oauth_login(*http(), opt_.nexus_oauth, o);   // minutes, in the browser: without the manager's lock
    if (!s.ok()) return s.error();
    const auto give_back = [&] { oauth_revoke(*http(), opt_.nexus_oauth, o.app_version, s.value()); };
    if (ctx.cancelled()) {   // given up while Nexus was answering
        give_back();
        return make_error(ErrorCode::Cancelled, "nexus", "Sign-in cancelled.", "");
    }
    auto u = c->sign_in_session(s.value());
    if (!u.ok()) {
        give_back();
        return u.error();
    }
    return nexus_status();
}

Status Manager::nexus_sign_out() {
    NexusClient* c = nullptr;
    fs::path profile;
    {
        std::lock_guard<std::mutex> lock(mu_);
        c = nexus_client_unlocked();
        profile = loc_.manager_dir / "nexus-browser";
    }
    const Status out = c->sign_out();
    (void)forget_browser_profile(profile);   // the sign-in of the download window goes too
    return out;
}

Result<NexusSearchPage> Manager::nexus_search(const NexusSearchQuery& q) {
    INexusSource* s = nullptr;
    {
        std::lock_guard<std::mutex> lock(mu_);
        s = nexus_unlocked();
    }
    return s->search(q);
}

Result<NexusModDetail> Manager::nexus_mod(int64_t mod_id) {
    INexusSource* s = nullptr;
    {
        std::lock_guard<std::mutex> lock(mu_);
        s = nexus_unlocked();
    }
    return s->mod(mod_id);
}

Result<NexusFileList> Manager::nexus_files(int64_t mod_id) {
    INexusSource* s = nullptr;
    {
        std::lock_guard<std::mutex> lock(mu_);
        s = nexus_unlocked();
    }
    return s->files(mod_id);
}

Result<fs::path> Manager::nexus_thumbnail(const std::string& url) {
    INexusSource* s = nullptr;
    {
        std::lock_guard<std::mutex> lock(mu_);
        s = nexus_unlocked();
    }
    return s->thumbnail(url);
}

Result<std::vector<MediaItem>> Manager::mod_media(int64_t nexus_id, const std::string& repo) {
    if (nexus_id > 0) {
        auto d = nexus_mod(nexus_id);
        if (!d.ok()) return d.error();
        return nexus_media(d.value());
    }
    if (!valid_github_repo(repo)) return make_error(ErrorCode::InvalidArgument, repo, "Not a repository name.", "");
    auto html = readme_kept(repo, {});
    if (!html.ok()) return html.error();
    return readme_media(html.value(), repo);
}

// GitHub allows 60 unsigned questions an hour, so an answer is kept for one; an older one is better than nothing when GitHub cannot be asked.
static constexpr auto kGithubFresh = std::chrono::hours(1);

Result<std::string> Manager::readme_kept(const std::string& repo, const std::string& file) {
    const fs::path kept = where().manager_dir / "cache" / "readme" / path_from_utf8(sha256_hex(ascii_lower(repo) + (file.empty() ? "" : "|" + file)).substr(0, 40) + ".html");
    std::error_code ec;
    if (fs::is_regular_file(kept, ec) && std::chrono::file_clock::now() - fs::last_write_time(kept, ec) < kGithubFresh)
        if (auto t = read_text_file(kept, 4u << 20); t.ok()) return t;
    IHttpClient* client = nullptr;
    {
        std::lock_guard<std::mutex> lock(mu_);
        client = http();
    }
    Result<std::string> html = client ? fetch_readme_html(*client, repo, file) : Result<std::string>(make_error(ErrorCode::NetworkError, "github", "This build has no way to reach the internet.", ""));
    if (!html.ok()) {
        if (auto t = read_text_file(kept, 4u << 20); t.ok()) return t;
        return html;
    }
    fs::create_directories(kept.parent_path(), ec);
    (void)write_file_atomic(kept, html.value());
    return html;
}

Result<GithubPage> Manager::github_page(const std::string& repo, const std::string& asset) {
    if (!valid_github_repo(repo)) return make_error(ErrorCode::InvalidArgument, repo, "Not a repository name.", "");
    GithubPage out;
    const fs::path kept = where().manager_dir / "cache" / "github" / path_from_utf8(sha256_hex(ascii_lower(repo) + "|" + asset).substr(0, 40) + ".json");
    std::error_code ec;
    auto read_kept = [&] {
        auto t = read_text_file(kept, 1u << 16);
        auto j = t.ok() ? Json::parse(t.value()) : Result<Json>(t.error());
        if (!j.ok() || !j->is_object()) return false;
        out.version = j->str("version");
        out.updated = j->str("updated");
        out.size = uint64_t(std::max<int64_t>(0, j->int_or("size")));
        out.downloads = uint64_t(std::max<int64_t>(0, j->int_or("downloads")));
        return true;
    };
    bool release = fs::is_regular_file(kept, ec) && std::chrono::file_clock::now() - fs::last_write_time(kept, ec) < kGithubFresh && read_kept();
    if (!release) {
        IReleaseResolver* resolver = nullptr;
        {
            std::lock_guard<std::mutex> lock(mu_);
            resolver = resolver_unlocked();
        }
        auto r = resolver ? resolver->latest(repo) : Result<ReleaseInfo>(make_error(ErrorCode::NetworkError, "github", "This build has no way to reach the internet.", ""));
        if (r.ok()) {
            release = true;
            out.version = r->tag.size() > 1 && (r->tag[0] == 'v' || r->tag[0] == 'V') && std::isdigit((unsigned char)r->tag[1]) ? r->tag.substr(1) : r->tag;
            out.updated = r->published_at;
            for (const ReleaseAsset& a : r->assets) out.downloads += a.downloads;
            if (auto a = pick_asset(r.value(), asset); a.ok()) out.size = a->size;
            Json j = Json::object_();
            j.set("version", out.version);
            j.set("updated", out.updated);
            j.set("size", Json::integer_(int64_t(out.size)));
            j.set("downloads", Json::integer_(int64_t(out.downloads)));
            fs::create_directories(kept.parent_path(), ec);
            (void)write_file_atomic(kept, j.dump(2) + "\n");
        } else {
            release = read_kept();
        }
    }
    auto html = readme_kept(repo, {});
    if (html.ok()) {
        out.text.set("en", readme_text(html.value()));
        if (html->find("README.pt-BR.md") != std::string::npos)
            if (auto pt = readme_kept(repo, "README.pt-BR.md"); pt.ok() && !pt->empty()) out.text.set("pt-BR", readme_text(pt.value()));
    } else if (!release) {
        return html.error();
    }
    return out;
}

int64_t Manager::nexus_guess_mod(const std::string& name) {
    std::lock_guard<std::mutex> lock(mu_);
    refresh_state_unlocked();
    auto it = state_.mods.find(name);
    if (it == state_.mods.end()) return 0;
    return guess_mod_id_from_file_name(it->second.source.asset);
}

// ------------------------------------------------------------------------------------------------------------- installing

// Is the folder `base` already the home of another main file of this Nexus mod?
bool Manager::main_folder_taken(int64_t mod_id, const std::string& base) {
    auto it = state_.mods.find(base);
    return it != state_.mods.end() && it->second.source.kind == "nexus" && it->second.source.nexus_mod_id == mod_id && it->second.source.extra.empty();
}

// The folder an installed copy of this file already lives in (an update goes into it), or "".
std::string Manager::nexus_folder_of(int64_t mod_id, const NexusFilePick& pick, const NexusFileList& files) {
    std::error_code ec;
    for (const auto& [name, meta] : state_.mods) {
        if (meta.source.kind != "nexus" || meta.source.nexus_mod_id != mod_id) continue;
        if (!fs::is_directory(loc_.mods_dir / path_from_utf8(name), ec)) continue;
        if (!pick.extra) {
            // A mod page can have several main files (a base and a ReShade preset, say). Only the same file, or a newer version of
            // it, goes into the folder that holds it; another main file gets a folder of its own instead of replacing this one.
            if (!meta.source.extra.empty()) continue;
            const int64_t installed = std::atoll(meta.source.variant_id.c_str());
            if (installed <= 0 || installed == pick.file_id || files.latest_of(installed) == pick.file_id) return name;
        } else if (!meta.source.extra.empty()) {
            const int64_t installed = std::atoll(meta.source.extra.c_str());
            if (installed == pick.file_id || (installed > 0 && files.latest_of(installed) == pick.file_id)) return name;
        }
    }
    return {};
}

Result<InstallOutcome> Manager::install_nexus_file_unlocked(const NexusInstallRequest& rq, const NexusFilePick& pick, const NexusFileList& files, const std::string& folder,
                                                            const OpContext& ctx_in, double lo, double hi) {
    const OpContext ctx = slice(ctx_in, lo, hi);
    INexusSource* nx = nexus_unlocked();
    IHttpClient* client = http();
    if (!client) return make_error(ErrorCode::NetworkError, "nexus", "This build has no way to reach the internet.", "Download the mod's file yourself and use Install from file.");
    const NexusFile* f = files.find(pick.file_id);
    const std::string page = nexus_mod_page(rq.mod_id, pick.file_id);
    if (f && !f->can_open)
        return make_error(is_multi_volume_name(f->file_name) ? ErrorCode::ArchiveMultiVolume : ErrorCode::Unsupported, f->file_name,
                          "\"" + f->file_name + "\" is a kind of file this version cannot open" + (is_multi_volume_name(f->file_name) ? " (one part of an archive split into several files)." : "."),
                          "Download it from the mod's page, unpack it, and install the folder as a .zip with Install from file.", {page});
    ctx.report_step("resolve", 0, 5, 0, 1, f ? f->name : std::to_string(pick.file_id));
    NexusRequest nr;
    nr.mod_id = rq.mod_id;
    nr.file_id = pick.file_id;
    nr.key = pick.key;
    nr.expires = pick.expires;
    auto asset = nx->resolve(nr);
    if (!asset.ok()) {
        Diagnostic d = asset.error();
        if (d.related.empty() && (d.code == ErrorCode::NexusNeedsWebsite || d.code == ErrorCode::NexusLinkExpired)) d.related.push_back(page);
        return d;
    }
    DownloadRequest dr;
    dr.url = asset->url;
    dr.size = f ? f->size_bytes : 0;
    dr.size_slack = f ? f->size_slack : 0;   // Nexus gives the size, not a checksum: the size is the integrity check we have
    dr.allow_unverified = true;
    dr.label = f && !f->file_name.empty() ? f->file_name : (f ? f->name : std::to_string(pick.file_id));
    auto dl = download_to_cache(*client, dr, download_options_unlocked(), slice(ctx, 5, 65), 0, 100);
    if (!dl.ok()) return dl.error();

    InstallRequest ir;
    ir.archive = dl->path;
    ir.name = folder;
    ir.variant = rq.archive_variant;
    ir.variant_name = rq.archive_variant_label;
    if (auto it = state_.mods.find(folder); ir.variant_name.empty() && it != state_.mods.end() && it->second.source.options.compare(0, 8, "convert=") == 0)
        ir.variant_name = it->second.source.options.substr(8);   // an update builds the version the player chose before
    ir.enable = rq.enable;
    ir.replace = rq.replace;
    ir.source.kind = "nexus";
    ir.source.url = page;   // the page, never the signed download link
    ir.source.asset = f ? f->file_name : std::string();
    ir.source.nexus_mod_id = rq.mod_id;
    ir.source.nexus_file_id = pick.file_id;
    ir.source.catalog = nexus_catalog_id(rq.mod_id);
    if (pick.extra) ir.source.extra = std::to_string(pick.file_id);
    else ir.source.variant_id = std::to_string(pick.file_id);
    ir.version = f && !f->version.empty() ? f->version : std::string();
    return install_unlocked(ir, ctx, 65, 100);
}

Result<CatalogInstallOutcome> Manager::install_nexus_unlocked(const NexusInstallRequest& rq, const OpContext& ctx, double lo, double hi) {
    if (rq.mod_id <= 0 || rq.files.empty()) return make_error(ErrorCode::InvalidArgument, "nexus", "There is no file to install.", "");
    INexusSource* nx = nexus_unlocked();
    if (!nx->available())
        return make_error(ErrorCode::NexusSignInRequired, "nexus", "Sign in to Nexus first.", "Open \"Sign in to Nexus\" and enter your personal key.");
    refresh_state_unlocked();
    auto files = nx->files(rq.mod_id);
    if (!files.ok()) return files.error();
    const std::string base = !rq.mod_name.empty() ? sanitize_mod_name(rq.mod_name) : "Nexus mod " + std::to_string(rq.mod_id);

    // one folder per file; refuse before downloading anything when a folder is in the way
    struct Step {
        NexusFilePick pick;
        std::string folder;
        bool replace = false;
    };
    std::vector<Step> steps;
    for (const NexusFilePick& p : rq.files) {
        Step s;
        s.pick = p;
        const NexusFile* f = files->find(p.file_id);
        std::string existing = !p.folder.empty() ? p.folder : nexus_folder_of(rq.mod_id, p, files.value());
        if (!existing.empty()) {
            s.folder = existing;
            s.replace = true;
        } else if (!p.folder.empty()) {
            s.folder = p.folder;
        } else if (!p.extra && !main_folder_taken(rq.mod_id, base)) {
            s.folder = base;
        } else {
            const std::string label = !p.label.empty() ? p.label : (f ? f->name : std::to_string(p.file_id));
            s.folder = sanitize_mod_name(clip_name(base + " - " + label, 100));
        }
        s.replace = s.replace || rq.replace;
        if (!s.replace)
            for (const std::string& n : subfolder_names(loc_.mods_dir))
                if (ascii_lower(n) == ascii_lower(s.folder))
                    return make_error(ErrorCode::AlreadyExists, s.folder, "A mod named \"" + s.folder + "\" is already installed.", "Update it instead, or remove it first.", {s.folder});
        steps.push_back(std::move(s));
    }
    CatalogInstallOutcome out;
    const size_t n = steps.size();
    std::vector<std::string> main_names, extra_names;
    for (size_t i = 0; i < n; ++i) {
        if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, std::to_string(rq.mod_id), "Cancelled.", "");
        const double a = lo + (hi - lo) * double(i) / double(n), b = lo + (hi - lo) * double(i + 1) / double(n);
        NexusInstallRequest one = rq;
        one.replace = steps[i].replace;
        auto r = install_nexus_file_unlocked(one, steps[i].pick, files.value(), steps[i].folder, ctx, a, b);
        if (!r.ok()) return r.error();
        if (r->status == InstallOutcome::Status::NeedsVariant) {
            out.status = CatalogInstallOutcome::Status::NeedsVariant;
            out.needs_variant = r->analysis;
            if (n == 1) out.resume = r->resume;
            return out;
        }
        out.names.push_back(r->name);
        (steps[i].pick.extra ? extra_names : main_names).push_back(r->name);
        out.installed.push_back(r.value());
    }
    // an extra goes just above its mod: it adds to what the mod does
    if (!main_names.empty() && !extra_names.empty()) {
        if (auto ov = order_unlocked(); ov.ok()) {
            auto next = ov->effective;
            for (const std::string& x : extra_names) {
                size_t at = 0;
                for (size_t j = 0; j < next.size(); ++j)
                    if (next[j].name == main_names.front()) at = j;
                if (auto mv = order_move(next, x, MoveSpec{MoveSpec::Kind::ToIndex, at}); mv.ok()) next = mv.value();
            }
            (void)commit_order(next);
        }
    }
    ctx.report_step("finish", hi, hi, 1, 1, base);
    return out;
}

Result<CatalogInstallOutcome> Manager::install_nexus(const NexusInstallRequest& rq, const OpContext& ctx) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    (void)apply_pending_unlocked();
    return install_nexus_unlocked(rq, ctx, 0, 100);
}

namespace {
// The checks a link passes before any request is made with it.
Status check_link(const NxmLink& link, int64_t now) {
    if (link.game != kNexusGameDomain)
        return make_error(ErrorCode::InvalidArgument, link.game, "That Nexus link is for another game (" + link.game + "), not Demon's Souls.", "Use the download button on a Demon's Souls mod.");
    if (!link.has_key()) return make_error(ErrorCode::NexusLinkExpired, "nexus", "That Nexus link has no download key.", "Click \"Mod Manager Download\" on the mod's file again.");
    if (link.expires < now)
        return make_error(ErrorCode::NexusLinkExpired, "nexus", "That Nexus link has expired.", "Click \"Mod Manager Download\" on the mod's file again.", {nexus_mod_page(link.mod_id, link.file_id)});
    return ok_status();
}

NexusFilePick pick_of(const NxmLink& link, const NexusFileList& files) {
    NexusFilePick p;
    p.file_id = link.file_id;
    p.key = link.key;
    p.expires = link.expires;
    const NexusFile* f = files.find(link.file_id);
    p.extra = f && !f->is_main() && !f->primary;
    if (f) p.label = f->name;
    return p;
}
}  // namespace

Result<NexusLinkPreview> Manager::preview_nexus_link(const NxmLink& link) {
    if (auto st = check_link(link, now()); !st.ok()) return st.error();
    INexusSource* nx = nullptr;
    {
        std::lock_guard<std::mutex> lock(mu_);
        nx = nexus_unlocked();
    }
    if (!nx->available()) return make_error(ErrorCode::NexusSignInRequired, "nexus", "Sign in to Nexus first.", "Open \"Sign in to Nexus\" and enter your personal key, then click the download again.");
    auto files = nx->files(link.mod_id);
    if (!files.ok()) return files.error();
    auto detail = nx->mod(link.mod_id);
    NexusLinkPreview out;
    out.mod_name = detail.ok() && !detail->info.name.empty() ? detail->info.name : "Nexus mod " + std::to_string(link.mod_id);
    const NexusFile* f = files->find(link.file_id);
    out.file_name = f && !f->file_name.empty() ? f->file_name : f && !f->name.empty() ? f->name : "file " + std::to_string(link.file_id);
    if (f) out.version = f->version;
    std::lock_guard<std::mutex> lock(mu_);
    refresh_state_unlocked();
    out.replaces = nexus_folder_of(link.mod_id, pick_of(link, files.value()), files.value());
    return out;
}

Result<CatalogInstallOutcome> Manager::install_nexus_link(const NxmLink& link, const OpContext& ctx) {
    if (auto st = check_link(link, now()); !st.ok()) return st.error();
    INexusSource* nx = nullptr;
    {
        std::lock_guard<std::mutex> lock(mu_);
        nx = nexus_unlocked();
    }
    if (!nx->available()) return make_error(ErrorCode::NexusSignInRequired, "nexus", "Sign in to Nexus first.", "Open \"Sign in to Nexus\" and enter your personal key, then click the download again.");
    auto files = nx->files(link.mod_id);
    if (!files.ok()) return files.error();
    auto detail = nx->mod(link.mod_id);
    NexusInstallRequest rq;
    rq.mod_id = link.mod_id;
    rq.mod_name = detail.ok() ? detail->info.name : std::string();
    rq.files.push_back(pick_of(link, files.value()));
    return install_nexus(rq, ctx);
}

// ------------------------------------------------------------------------------------------------------ linking by hand

Result<NexusLinkInfo> Manager::link_nexus(const std::string& name, int64_t mod_id, int64_t file_id) {
    if (mod_id <= 0) return make_error(ErrorCode::InvalidArgument, name, "That is not a Nexus mod page.", "Paste the address of the mod's page, like nexusmods.com/demonssouls/mods/91.");
    INexusSource* nx = nullptr;
    ModMeta meta;
    {
        std::lock_guard<std::mutex> lock(mu_);
        refresh_state_unlocked();
        std::error_code ec;
        if (!valid_mod_name(name) || !fs::is_directory(loc_.mods_dir / path_from_utf8(name), ec))
            return make_error(ErrorCode::NotFound, name, "There is no mod named \"" + name + "\" in the mods folder.", "Refresh the list and try again.");
        auto it = state_.mods.find(name);
        if (it != state_.mods.end()) meta = it->second;
        if (meta.source.kind == "nexus" || meta.source.kind == "github" || meta.source.kind == "generated")
            return make_error(ErrorCode::InvalidArgument, name, "\"" + name + "\" already comes with its own page.", "");
        nx = nexus_unlocked();
    }
    if (!nx->available()) return make_error(ErrorCode::NexusSignInRequired, "nexus", "Sign in to Nexus first.", "Open \"Sign in to Nexus\" and enter your personal key.");
    auto files = nx->files(mod_id);
    if (!files.ok()) return files.error();
    const NexusFile* pick = nullptr;
    std::string how;
    if (file_id > 0) {
        pick = files->find(file_id);
        how = "name";
    } else {
        for (const NexusFile& f : files->files)
            if (!pick && !meta.source.asset.empty() && ascii_lower(f.file_name) == ascii_lower(meta.source.asset)) {
                pick = &f;
                how = "name";
            }
        if (!pick && !meta.version.empty())
            for (const NexusFile& f : files->files)
                if (!pick && f.is_main() && f.version == meta.version) {
                    pick = &f;
                    how = "version";
                }
        if (!pick)
            for (const NexusFile& f : files->files)
                if (!pick && f.primary && f.is_main()) {
                    pick = &f;
                    how = "main";
                }
        if (!pick)
            for (const NexusFile& f : files->files)
                if (!pick && f.is_main()) {
                    pick = &f;
                    how = "newest";
                }
    }
    if (!pick) return make_error(ErrorCode::NotFound, std::to_string(mod_id), "That Nexus page has no file this program can match with your copy.", "Check that the page is for the same mod.");
    NexusLinkInfo info;
    info.mod_id = mod_id;
    info.file_id = pick->file_id;
    info.file_name = pick->file_name;
    info.version = pick->version;
    info.matched_by = how;
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ModMeta& m = state_.mods[name];
    if (m.source.kind != "nexus") m.source.arrived = m.source.kind == "file" ? "file" : m.source.kind == "unknown" ? "folder" : "";
    m.source.kind = "nexus";
    m.source.url = nexus_mod_page(mod_id);
    m.source.nexus_mod_id = mod_id;
    m.source.nexus_file_id = pick->file_id;
    m.source.catalog = nexus_catalog_id(mod_id);
    m.source.variant_id = std::to_string(pick->file_id);
    m.source.extra.clear();
    if (m.version.empty()) m.version = pick->version;
    if (auto sv = save_state_unlocked(); !sv.ok()) return sv.error();
    return info;
}

}  // namespace desmm
