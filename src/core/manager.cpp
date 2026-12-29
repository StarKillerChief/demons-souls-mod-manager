// SPDX-License-Identifier: MIT
#include "desmm/manager.hpp"

#include <algorithm>
#include <set>

#include "desmm/platform.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {

size_t CheckReport::count(const std::string& severity) const {
    return size_t(std::count_if(issues.begin(), issues.end(), [&](const CheckIssue& i) { return i.severity == severity; }));
}

Manager::Manager(ManagerOptions options) : opt_(std::move(options)) {}
Manager::~Manager() = default;

namespace {
std::string file_sig(const fs::path& p) {
    std::error_code ec;
    const auto sz = fs::file_size(p, ec);
    if (ec) return "";
    const auto t = fs::last_write_time(p, ec);
    if (ec) return "";
    return std::to_string(sz) + ":" + std::to_string(t.time_since_epoch().count());
}
}  // namespace

Result<std::unique_ptr<Manager>> Manager::open(ManagerOptions options) {
    std::unique_ptr<Manager> m(new Manager(std::move(options)));
    m->loc_ = locate(m->opt_.locate);
    auto st = load_state(m->loc_.manager_dir / "state.json");
    if (!st.ok()) return st.error();
    m->state_ = std::move(st.value());
    m->state_sig_ = file_sig(m->loc_.manager_dir / "state.json");
    m->hashes_ = std::make_unique<HashCache>(m->loc_.manager_dir / "hashcache.json");
    m->restore_ = std::make_unique<RestoreStore>(m->loc_.manager_dir, m->loc_.mods_dir, *m->hashes_);
    if (m->opt_.apply_pending_on_open) {
        std::lock_guard<std::mutex> lock(m->mu_);
        (void)m->apply_pending_unlocked();   // a failure here is reported again by the next explicit call
    }
    {
        std::lock_guard<std::mutex> lock(m->mu_);
        m->migrate_merged_unlocked();
    }
    return m;
}

int64_t Manager::now() const { return opt_.clock ? opt_.clock() : unix_now(); }

namespace {
bool same_folder(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    if (fs::equivalent(a, b, ec) && !ec) return true;
    auto plain = [](const fs::path& p) {
        std::string s = ascii_lower(path_to_utf8(p.lexically_normal()));
        for (char& c : s)
            if (c == '\\') c = '/';
        while (!s.empty() && s.back() == '/') s.pop_back();
        return s;
    };
    return plain(a) == plain(b);
}
}  // namespace

bool no_visible_difference(const ModMeta& meta) {
    return meta.source.nexus_mod_id == 8 || ascii_lower(meta.source.asset).rfind("gray outline removal-8-", 0) == 0;
}

// Is a running Soulbrandt the one whose mods we manage? Another copy (a test build, a portable one elsewhere) reads its own
// folders, so its running changes nothing here. When that cannot be told, the answer is yes: a change then waits.
bool Manager::running_unlocked() const {
    if (opt_.game_running) return opt_.game_running();
    const std::vector<std::string> running = opt_.game_processes ? opt_.game_processes() : running_process_paths(loc_.exe_name);
    for (const std::string& exe : running) {
        if (exe.empty() || loc_.program_dir.empty()) return true;
        const fs::path dir = path_from_utf8(exe).parent_path();
        if (same_folder(dir, loc_.program_dir)) return true;
        // another copy, but it may share the user's data folder (a copy without portable.txt)
        LocateOptions other = opt_.locate;
        other.program_dir = path_to_utf8(dir);
        other.mods_dir.clear();
        other.data_dir.clear();
        other.manager_dir.clear();
        other.use_environment = other.probe_running_process = other.search_near_executable = false;
        if (same_folder(locate(other).mods_dir, loc_.mods_dir)) return true;
    }
    return false;
}

bool Manager::game_running() const {
    std::lock_guard<std::mutex> lock(mu_);
    return running_unlocked();
}

IHttpClient* Manager::http() {
    if (opt_.http) return opt_.http;
    if (!owned_http_) owned_http_ = make_default_http_client();
    return owned_http_.get();
}

const GameIndex* Manager::game_index() {
    if (!game_loaded_) {
        game_loaded_ = true;
        if (!loc_.game_usrdir.empty()) {
            GameIndex g = GameIndex::scan(loc_.game_usrdir);
            if (!g.empty()) game_ = std::move(g);
        }
    }
    return game_ ? &*game_ : nullptr;
}

void Manager::reload_game_index() {
    std::lock_guard<std::mutex> lock(mu_);
    game_loaded_ = false;
    game_.reset();
}

Status Manager::save_state_unlocked() {
    auto st = save_state(loc_.manager_dir / "state.json", state_);
    state_sig_ = file_sig(loc_.manager_dir / "state.json");
    return st;
}

void Manager::refresh_state_unlocked() {
    const std::string sig = file_sig(loc_.manager_dir / "state.json");
    if (sig == state_sig_) return;
    auto st = load_state(loc_.manager_dir / "state.json");
    if (st.ok()) {
        state_ = std::move(st.value());
        state_sig_ = sig;
    }
}

bool Manager::lock_for_change(ProcessLock& lock, Diagnostic* why) {
    if (!lock.acquire(loc_.manager_dir / "manager.lock", opt_.lock_wait_ms)) {
        if (why)
            *why = make_error(ErrorCode::IoError, "manager.lock",
                              "Another copy of the mod manager is busy changing your mods. Wait for it to finish, then try again.",
                              "Try again in a moment.");
        return false;
    }
    refresh_state_unlocked();
    return true;
}

Status Manager::refuse_while_running(const std::string& what) const {
    if (!running_unlocked()) return ok_status();
    return make_error(ErrorCode::GameRunning, what, "Soulbrandt is running, so " + what + " has to wait. The game reads mods only when it starts and may have the mod's files open.",
                      "Close the game, then try again.");
}

fs::path Manager::staging_dir() const {
    if (same_volume(loc_.manager_dir, loc_.mods_dir)) return loc_.manager_dir / "staging";
    fs::path p = loc_.mods_dir.lexically_normal();
    if (!p.has_filename()) p = p.parent_path();
    return p.parent_path() / (path_to_utf8(p.filename()) + "-desmm-staging");
}

// ------------------------------------------------------------------------------------------------------- the order

Result<OrderView> Manager::order_unlocked() {
    OrderView v;
    ParsedOrder parsed;
    auto file = read_order(loc_.mods_dir, &parsed, &v.dropped);
    if (!file.ok()) return file.error();
    v.file = std::move(file.value());
    v.duplicates = parsed.duplicates;
    if (state_.pending_order) {
        ParsedOrder p;
        p.entries = *state_.pending_order;
        v.pending = resolve_order(p, subfolder_names(loc_.mods_dir));
        v.effective = *v.pending;
    } else {
        v.effective = v.file;
    }
    // The mod profile (me3 format): when it is usable the game reads it instead of load_order.txt (docs/143 2c).
    v.profile = read_profile(loc_.profile_file, loc_.mods_dir, loc_.plugins_allowed);
    if (v.profile.usable) {
        v.profile_effective = v.profile.window_order(subfolder_names(loc_.mods_dir));
        for (const ProfilePackage& p : v.profile.packages)
            if (!p.in_mods_dir) v.profile_folders[p.name] = p.folder;
    }
    return v;
}

Status Manager::refuse_with_profile(const OrderView& ov) const {
    if (!ov.profile.usable) return ok_status();
    return make_error(ErrorCode::ProfileActive, path_to_utf8(ov.profile.file),
                      "Soulbrandt is reading a mod profile (" + path_to_utf8(ov.profile.file.filename()) +
                          "), so it ignores load_order.txt and this change would do nothing.",
                      "Change the profile, or remove it to use this list again.");
}

Result<Profile> Manager::profile() {
    std::lock_guard<std::mutex> lock(mu_);
    return read_profile(loc_.profile_file, loc_.mods_dir, loc_.plugins_allowed);
}

Result<OrderView> Manager::order() {
    std::lock_guard<std::mutex> lock(mu_);
    (void)apply_pending_unlocked();
    return order_unlocked();
}

Result<PendingReport> Manager::apply_pending_unlocked() {
    PendingReport r;
    refresh_state_unlocked();
    if (!state_.pending_order) return r;
    r.had_pending = true;
    if (running_unlocked()) return r;   // still waiting
    // A read (list, order) may find a change to apply; it never waits for another process, it tries again next time.
    ProcessLock own;
    if (proc_lock_depth_ == 0) {
        if (!own.acquire(loc_.manager_dir / "manager.lock", 0)) return r;
        refresh_state_unlocked();
        if (!state_.pending_order) return r;
    }
    ParsedOrder p;
    p.entries = *state_.pending_order;
    const auto resolved = resolve_order(p, subfolder_names(loc_.mods_dir));
    if (auto st = write_order(loc_.mods_dir, resolved); !st.ok()) return st.error();
    state_.pending_order.reset();
    if (auto st = save_state_unlocked(); !st.ok()) return st.error();
    r.applied = true;
    r.entries = resolved.size();
    return r;
}

Result<PendingReport> Manager::apply_pending() {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    return apply_pending_unlocked();
}

// Writes the order now, or queues it while the game runs (it reads the file only at start, and rewrites it from
// its own Mods window, so a change made under it could be lost).
Status Manager::commit_order(const std::vector<OrderEntry>& next, bool* queued) {
    ParsedOrder p;
    p.entries = next;
    const auto resolved = resolve_order(p, subfolder_names(loc_.mods_dir));
    if (queued) *queued = false;
    if (running_unlocked()) {
        auto file = read_order(loc_.mods_dir);
        if (file.ok() && file.value() == resolved) {
            if (state_.pending_order) {
                state_.pending_order.reset();
                return save_state_unlocked();
            }
            return ok_status();
        }
        state_.pending_order = resolved;
        if (queued) *queued = true;
        return save_state_unlocked();
    }
    if (auto st = write_order(loc_.mods_dir, resolved); !st.ok()) return st;
    if (state_.pending_order) {
        state_.pending_order.reset();
        return save_state_unlocked();
    }
    return ok_status();
}

Status Manager::set_enabled(const std::string& name, bool on) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    (void)apply_pending_unlocked();
    auto ov = order_unlocked();
    if (!ov.ok()) return ov.error();
    if (auto st = refuse_with_profile(ov.value()); !st.ok()) return st;
    auto next = order_set_enabled(ov->effective, name, on);
    if (!next.ok()) return next.error();
    return commit_order(next.value());
}

Status Manager::move(const std::string& name, const MoveSpec& spec) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    (void)apply_pending_unlocked();
    auto ov = order_unlocked();
    if (!ov.ok()) return ov.error();
    if (auto st = refuse_with_profile(ov.value()); !st.ok()) return st;
    auto next = order_move(ov->effective, name, spec);
    if (!next.ok()) return next.error();
    return commit_order(next.value());
}

Status Manager::set_order(const std::vector<OrderEntry>& order) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    (void)apply_pending_unlocked();
    if (auto ov = order_unlocked(); ov.ok()) {
        if (auto st = refuse_with_profile(ov.value()); !st.ok()) return st;
    }
    return commit_order(order);
}

Status Manager::forget_missing() {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    (void)apply_pending_unlocked();
    auto ov = order_unlocked();
    if (!ov.ok()) return ov.error();
    if (ov->dropped.empty()) return ok_status();
    if (auto st = refuse_with_profile(ov.value()); !st.ok()) return st;
    return commit_order(ov->effective);
}

// ----------------------------------------------------------------------------------------------------- the listing

Result<std::vector<ModView>> Manager::list_unlocked(bool collect_files) {
    auto ov = order_unlocked();
    if (!ov.ok()) return ov.error();
    ScanOptions so;
    so.game = game_index();
    so.collect_files = collect_files;
    std::vector<ModView> out;
    std::map<std::string, std::pair<bool, size_t>> in_file;   // name -> (on, index) as load_order.txt has it now
    for (size_t i = 0; i < ov->file.size(); ++i) in_file[ov->file[i].name] = {ov->file[i].on, i};
    const bool by_profile = ov->profile_effective.has_value();
    const std::vector<OrderEntry>& shown = by_profile ? *ov->profile_effective : ov->effective;
    for (size_t i = 0; i < shown.size(); ++i) {
        const OrderEntry& e = shown[i];
        ModView v;
        const auto outside = ov->profile_folders.find(e.name);
        v.outside_mods = by_profile && outside != ov->profile_folders.end();
        v.info = classify_mod(v.outside_mods ? outside->second : loc_.mods_dir / path_from_utf8(e.name), so);
        if (v.outside_mods) v.info.name = e.name;
        v.info.enabled = e.on;
        v.position = i;
        v.from_profile = by_profile;
        const auto f = in_file.find(e.name);
        v.file_enabled = f != in_file.end() && f->second.first;
        v.queued = !by_profile && ov->pending && (f == in_file.end() || f->second.first != e.on || f->second.second != i);
        if (auto it = state_.mods.find(e.name); it != state_.mods.end()) v.meta = it->second;
        else v.adopted = true;
        v.adapted = v.meta.adapted;
        v.adapted_for = v.meta.adapted_for;
        out.push_back(std::move(v));
    }
    return out;
}

Result<std::vector<ModView>> Manager::list(bool collect_files) {
    std::lock_guard<std::mutex> lock(mu_);
    (void)apply_pending_unlocked();
    return list_unlocked(collect_files);
}

Result<ConflictIndex> Manager::conflicts(bool only_enabled) {
    std::lock_guard<std::mutex> lock(mu_);
    (void)apply_pending_unlocked();
    auto views = list_unlocked(true);
    if (!views.ok()) return views.error();
    std::vector<ModInfo> infos;
    for (ModView& v : views.value()) infos.push_back(std::move(v.info));
    return build_conflicts(infos, only_enabled);
}

// -------------------------------------------------------------------------------------------------- restore points

Result<std::vector<RestorePoint>> Manager::restore_points() {
    std::lock_guard<std::mutex> lock(mu_);
    return restore_->list();
}

void Manager::tidy_after_op() {
    restore_->prune(opt_.restore_limits, now());
    purge_trash(loc_.manager_dir, now(), opt_.trash_days);
    hashes_->save();
}

Result<RestorePoint> Manager::create_restore_point(const std::string& label, const OpContext& ctx) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    (void)apply_pending_unlocked();
    auto p = restore_->create("manual", label.empty() ? "Restore point" : label, now(), ctx);
    if (p.ok()) tidy_after_op();
    return p;
}

Status Manager::delete_restore_points(const std::vector<std::string>& ids) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    return restore_->remove_chosen(ids);
}

Result<RestorePoint> Manager::begin_bisection(const OpContext& ctx) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    (void)apply_pending_unlocked();
    auto p = restore_->create("bisect", "Before looking for the mod that causes a problem", now(), ctx);
    if (p.ok()) tidy_after_op();
    return p;
}

Result<RestoreReport> Manager::apply_restore_point(const std::string& id, const OpContext& ctx) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    if (auto st = refuse_while_running("restoring the mods folder"); !st.ok()) return st.error();
    (void)apply_pending_unlocked();
    auto r = restore_->apply(id, now(), ctx);
    if (!r.ok()) return r;
    // the records were put back too; reload them, and drop any queued order (the order file is authoritative now)
    auto st = load_state(loc_.manager_dir / "state.json");
    if (st.ok()) state_ = std::move(st.value());
    state_.pending_order.reset();
    if (auto sv = save_state_unlocked(); !sv.ok()) return sv.error();
    tidy_after_op();
    return r;
}

// ---------------------------------------------------------------------------------------------- records, checking

Status Manager::set_meta(const std::string& name, const MetaPatch& patch) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    std::error_code ec;
    if (!valid_mod_name(name) || !fs::is_directory(loc_.mods_dir / path_from_utf8(name), ec))
        return make_error(ErrorCode::NotFound, name, "There is no mod named \"" + name + "\" in the mods folder.", "Refresh the list and try again.");
    ModMeta& m = state_.mods[name];
    if (patch.note) m.note = *patch.note;
    if (patch.color) m.color = *patch.color;
    if (patch.group) m.group = *patch.group;
    if (patch.ignored_update_version) m.ignored_update_version = *patch.ignored_update_version;
    return save_state_unlocked();
}

Result<ManagerState> Manager::state() {
    std::lock_guard<std::mutex> lock(mu_);
    refresh_state_unlocked();
    return state_;
}

Status Manager::housekeeping() {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    tidy_after_op();
    std::error_code ec;
    if (fs::is_directory(staging_dir(), ec)) remove_all_quiet(staging_dir());
    return ok_status();
}

Result<CheckReport> Manager::check() {
    std::lock_guard<std::mutex> lock(mu_);
    CheckReport rep;
    auto add = [&](const char* sev, const char* code, std::string subject, std::string msg, std::string msg_pt = {}) {
        rep.issues.push_back({sev, code, std::move(subject), std::move(msg), std::move(msg_pt)});
    };
    std::error_code ec;
    if (!loc_.program_found) add("warning", "soulbrandt.not_found", "", "Soulbrandt's program folder was not found. The mods folder is still used as given.");
    else if (!loc_.version_known) add("warning", "soulbrandt.version_unknown", path_to_utf8(loc_.program_dir), "Soulbrandt's version could not be read.");
    else if (!loc_.mods_supported) add("error", "soulbrandt.too_old", loc_.version, "Soulbrandt " + loc_.version + " has no mods support. Mods need 0.2.0 or newer.");
    if (!fs::is_directory(loc_.mods_dir, ec)) add("info", "mods.no_folder", path_to_utf8(loc_.mods_dir), "The mods folder does not exist yet; it is created with the first mod.");
    if (running_unlocked()) add("info", "game.running", "", "Soulbrandt is running: order changes are queued until it closes.");
    if (state_.pending_order) add("info", "order.pending", "", "An order change is queued and will be applied when the game closes.");

    // the order file
    ParsedOrder parsed;
    std::vector<std::string> dropped;
    auto order = read_order(loc_.mods_dir, &parsed, &dropped);
    if (!order.ok()) return order.error();
    for (const std::string& d : dropped) add("warning", "order.missing_folder", d, "load_order.txt names \"" + d + "\", but there is no such folder; the game drops the line.");
    for (const std::string& d : parsed.duplicates) add("warning", "order.duplicate", d, "load_order.txt lists \"" + d + "\" more than once; only the first line counts.");
    if (parsed.unknown_lines) add("info", "order.unknown_lines", "", std::to_string(parsed.unknown_lines) + " line(s) in load_order.txt are not 'on' or 'off' lines and are ignored by the game.");

    // the mod profile (docs/143 2c) and its natives (section 8)
    {
        const Profile pr = read_profile(loc_.profile_file, loc_.mods_dir, loc_.plugins_allowed);
        if (pr.present && pr.usable)
            add("info", "profile.active", path_to_utf8(pr.file),
                "Soulbrandt reads the mod profile " + path_to_utf8(pr.file.filename()) + " and does not read load_order.txt. The profile decides which mods are on and their order; this manager shows it but does not change it.");
        else if (pr.present)
            add("warning", "profile.unused", path_to_utf8(pr.file), "Soulbrandt cannot use the mod profile " + path_to_utf8(pr.file.filename()) + " (" + pr.why_not + "), so it reads load_order.txt.");
        for (const std::string& m : pr.missing) add("warning", "profile.missing_folder", m, "The mod profile lists \"" + m + "\", but its folder is not there; Soulbrandt passes it over.");
        for (const ProfileNative& n : pr.natives) {
            if (n.status == PluginStatus::NotThere) add("warning", "plugin.not_there", n.path, "The mod profile lists the plugin " + n.path + ", but the file is not there.");
            else if (n.status == PluginStatus::Allowed) add("info", "plugin.allowed", n.path, "The plugin " + n.file_name + " is allowed by the player. While it is loaded, online play is off.");
            else if (n.status == PluginStatus::Changed) add("warning", "plugin.changed", n.path, "The plugin " + n.file_name + " changed since the player allowed it, so the game will ask again before loading it.");
            else add("info", "plugin.not_allowed", n.path, "The plugin " + n.file_name + " is not allowed yet. The game asks the player in its Mods window; the manager never allows a plugin.");
        }
    }

    // folders the game would take for mods that are really leftovers
    for (const std::string& n : subfolder_names(loc_.mods_dir)) {
        const std::string low = ascii_lower(n);
        if (low.size() > 4 && (low.compare(low.size() - 4, 4, ".new") == 0 || low.compare(low.size() - 4, 4, ".old") == 0))
            add("warning", "mods.leftover_folder", n, "\"" + n + "\" looks like a leftover of an interrupted install or update; the game lists it as a mod.");
    }
    // records of mods that are gone
    for (const auto& [name, meta] : state_.mods) {
        (void)meta;
        if (!fs::is_directory(loc_.mods_dir / path_from_utf8(name), ec)) add("info", "state.orphan", name, "The manager has a record for \"" + name + "\", but its folder is gone.");
    }
    // every mod
    auto views = list_unlocked(false);
    if (!views.ok()) return views.error();
    std::vector<std::string> gameplay_on;
    for (const ModView& v : views.value()) {
        if (!v.info.usable()) {
            add(v.info.enabled ? "warning" : "info", ("mod." + std::string(problem_code(v.info.problem))).c_str(), v.info.name,
                std::string(problem_label(v.info.problem)) + ": " + v.info.reason,
                v.info.problem == Problem::FixIt && !v.info.needs_compressed.empty()
                    ? std::string("O jogo nunca abre estes arquivos desse jeito: ele abre s\xC3\xB3 a vers\xC3\xA3o compactada (.dcx). \"Corrigir\" cria essa vers\xC3\xA3o a partir dos arquivos do pr\xC3\xB3prio mod.")
                    : std::string());
            // why it does not load: a package made for another tool (docs/compatibility.md)
            const CompatReport cr = analyze_compat_folder(v.info.folder);
            for (const CompatFinding& f : cr.findings)
                if (f.action >= CompatAction::Warn) add("warning", ("compat." + f.code).c_str(), v.info.name, f.reason + (f.action == CompatAction::Convert ? " The manager can build it from your own game files: desmm convert." : ""));
        } else if (v.info.enabled && v.info.kind == Kind::Gameplay && v.info.name != kMergedModName) {
            gameplay_on.push_back(v.info.name);
        }
        if (v.info.usable() && v.info.unused_files > 0)
            add("info", "mod.unused_files", v.info.name, "The game never opens " + std::to_string(v.info.unused_files) + " of its files, so they change nothing.",
                "O jogo nunca abre " + std::to_string(v.info.unused_files) + " arquivo(s) deste mod, ent\xC3\xA3o eles n\xC3\xA3o mudam nada.");
        if (!v.info.needs_compressed.empty() && v.info.problem != Problem::FixIt) {   // all of them: "Fix it" says it
            std::string names;
            for (size_t i = 0; i < v.info.needs_compressed.size() && i < 4; ++i) names += (i ? ", " : "") + v.info.needs_compressed[i];
            add("warning", "mod.uncompressed_only", v.info.name,
                "The game never opens " + names + " as it is: it opens only the .dcx form, which this mod does not have. \"fix\" makes it from the mod's own files.",
                "O jogo nunca abre " + names + " desse jeito: ele abre s\xC3\xB3 a vers\xC3\xA3o .dcx, que o mod n\xC3\xA3o traz. \"Corrigir\" cria essa vers\xC3\xA3o a partir dos arquivos do pr\xC3\xB3prio mod.");
        }
        if (auto meta = state_.mods.find(v.info.name); meta != state_.mods.end() && no_visible_difference(meta->second))
            add("info", "mod.no_visible_difference", v.info.name, kNoDifferenceEn, kNoDifferencePt);
        if (v.info.usable() && v.info.unread_files > v.info.needs_compressed.size()) {
            std::string en, pt;
            for (const UnreadGroup& g : v.info.unread) {
                en += (en.empty() ? "" : "; ") + std::to_string(g.count) + " (" + g.reason + ")";
                pt += (pt.empty() ? "" : "; ") + std::to_string(g.count) + " (" + g.reason_pt + ")";
            }
            add("info", "mod.unread_files", v.info.name, std::to_string(v.info.unread_files) + " of its files are not used by the game: " + en + ". They change nothing.",
                std::to_string(v.info.unread_files) + " arquivo(s) deste mod n\xC3\xA3o s\xC3\xA3o usados pelo jogo: " + pt + ". Eles n\xC3\xA3o mudam nada.");
        }
    }
    // mods that hide each other's changes (a whole file the game takes from the higher mod only)
    if (auto full = list_unlocked(true); full.ok()) {
        if (auto mp = merge_plan_unlocked(full.value(), nullptr); mp.ok()) {
            for (const HiddenContent& h : mp->hidden)
                add("warning", h.combinable ? "conflict.hidden_textures" : "conflict.hidden_files", h.loser, h.message, h.message_pt);
            if (mp->pair.state == "combined") {
                if (mp->merged_mod_present && mp->up_to_date) add("info", "pair.combined", mp->pair.archstones + ", " + mp->pair.ruler, kPairNoteEn, kPairNotePt);
                else if (!mp->merged_mod_present)
                    add("warning", "pair.pending", mp->pair.archstones + ", " + mp->pair.ruler, "These two mods can work together. Run \"merge\" to combine them.",
                        "Esses dois mods podem funcionar juntos. Rode \"merge\" para combin\xC3\xA1-los.");
            }
            if (mp->merged_mod_present && !mp->up_to_date)
                add("warning", "merge.stale", kMergedModName, "The combined mods do not match the mods any more. Run \"merge\" to rebuild them.",
                    "Os mods combinados n\xC3\xA3o batem mais com os mods (algum mudou). Combine de novo para refazer.");
        }
    }
    if (!gameplay_on.empty()) {
        std::string names;
        for (const auto& n : gameplay_on) names += (names.empty() ? "" : ", ") + n;
        add("info", "online.offline", names, "Playing offline: gameplay mods are on (" + names + ").");
    }
    // leftovers of ours
    if (fs::is_directory(staging_dir(), ec) && !subfolder_names(staging_dir()).empty()) add("info", "manager.staging_leftover", path_to_utf8(staging_dir()), "An interrupted install left temporary files; housekeeping removes them.");
    return rep;
}

}  // namespace desmm
