// SPDX-License-Identifier: MIT
#include "ui/backend_core.hpp"
#include "ui/redact.hpp"
#include "ui/compat_ui.hpp"

#include <cstring>
#include <miniz.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

#include "desmm/incompatible.hpp"
#include "desmm/nexus.hpp"
#include "desmm/platform.hpp"
#include "desmm/util.hpp"
#include "ui/platform_ui.hpp"

namespace fs = std::filesystem;

namespace desmm::ui {

namespace {

uint32_t swatch_of(const std::string& name) {
    uint32_t h = 2166136261u;
    for (unsigned char c : name) h = (h ^ c) * 16777619u;
    return 0x1a1a1a + (h & 0x3f3f3f);
}

std::string source_label(const ModSource& s, bool adopted) {
    if (adopted && s.kind == "unknown") return "Pasta";
    if (s.kind == "github" || s.kind == "generated") return "GitHub";
    if (s.kind == "nexus") return "Nexus";
    if (s.kind == "randomizer") return "Randomizer";
    if (s.kind == "file") return "Arquivo";
    return "Pasta";
}

/// How the mod came to this PC. Before 0.1.2 a mod tied to its page kept no note of it, but its address names no file.
std::string arrival_of(const ModSource& s, bool adopted) {
    if (!s.arrived.empty()) return s.arrived;
    if (s.kind == "file") return "file";
    if (s.kind == "nexus") return s.url.find("file_id=") == std::string::npos ? "file" : "app";
    if (s.kind == "github" || s.kind == "generated") return "app";
    return s.kind == "unknown" && adopted ? "folder" : "";
}

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower((unsigned char)c));
    return s;
}

}  // namespace

// What must not leave this PC in a log or a report: the Nexus key, the account's name and the query of any address
// (download keys and signed links live there).
std::string CoreBackend::scrub(std::string text) {
    std::vector<std::string> secrets;
    if (IKeyStore* keys = opt_.nexus_keys) {
        if (auto k = keys->load(); k.ok()) secrets.push_back(k.value());
    } else if (Manager* m = mgr(nullptr)) {
        if (auto k = DpapiKeyStore(m->where().manager_dir / "nexus.key").load(); k.ok()) secrets.push_back(k.value());
    }
    if (opt_.nexus_oauth.usable()) {
        Result<std::string> held = std::string();
        if (opt_.nexus_sessions) held = opt_.nexus_sessions->load();
        else if (Manager* m = mgr(nullptr)) held = DpapiKeyStore(m->where().manager_dir / "nexus.session").load();
        if (held.ok() && !held->empty())
            if (auto s = NexusSession::from_json(held.value()); s.ok()) {
                secrets.push_back(s->access);
                secrets.push_back(s->refresh);
            }
    }
    {
        std::lock_guard<std::mutex> l(secret_mu_);
        secrets.insert(secrets.end(), account_names_.begin(), account_names_.end());
    }
    for (const std::string& s : secrets) {
        if (s.size() < 3) continue;
        for (size_t at = 0; (at = text.find(s, at)) != std::string::npos; at += 3) text.replace(at, s.size(), "***");
    }
    for (size_t at = 0; (at = text.find("://", at)) != std::string::npos;) {
        const size_t end = std::min(text.find_first_of(" \t\r\n\"'<>[]", at + 3), text.size());
        const size_t q = text.find_first_of("?#", at + 3);
        if (q < end) text.erase(q, end - q);
        at += 3;
    }
    return text;
}

CoreBackend::CoreBackend(CoreBackendOptions opt) : opt_(std::move(opt)) {}

ErrorInfo CoreBackend::to_error(const Diagnostic& d) {
    ErrorInfo e;
    e.code = int(d.code);
    e.subject = d.subject;
    e.message = d.message;
    e.hint = d.hint;
    if (d.code == ErrorCode::NexusRateLimited && !d.related.empty()) e.subject = d.related.front();   // the seconds to wait
    if ((d.code == ErrorCode::ModIncompatible || d.code == ErrorCode::ModUnsafe || d.code == ErrorCode::NotApproved) && !d.related.empty()) e.detail_pt = d.related.front();   // the analysis's PT-BR sentence
    return e;
}

OpResult CoreBackend::to_result(const Status& st) {
    OpResult r;
    if (!st.ok()) {
        r.ok = false;
        r.cancelled = st.error().code == ErrorCode::Cancelled;
        r.error = to_error(st.error());
        log("error " + std::to_string(r.error.code) + " [" + r.error.subject + "] " + r.error.message);
    }
    return r;
}

OpContext CoreBackend::make_ctx(const ProgressFn& p, const std::atomic<bool>* cancel) {
    OpContext ctx;
    ctx.cancel = cancel;
    if (p)
        ctx.on_progress = [p](const desmm::Progress& in) {
            Progress out;
            out.step = in.step;
            out.percent = in.percent;
            out.done = in.done;
            out.total = in.total;
            out.item = in.item;
            p(out);
        };
    return ctx;
}

bool CoreBackend::open_locked(ErrorInfo* err) {
    if (mgr_) return true;
    ManagerOptions mo;
    mo.locate = opt_.locate;
    mo.app_version = opt_.app_version;
    mo.http = opt_.http;
    mo.pair_recipe = opt_.pair_recipe;
    mo.releases = opt_.releases;
    mo.runner = opt_.runner;
    mo.builtin_catalog = opt_.builtin_catalog;
    mo.official_catalog = opt_.official_catalog;
    mo.default_catalog_urls = opt_.default_catalog_urls;
    mo.nexus_keys = opt_.nexus_keys;
    mo.nexus_oauth = opt_.nexus_oauth;
    mo.nexus_sessions = opt_.nexus_sessions;
    auto m = Manager::open(std::move(mo));
    if (!m.ok()) {
        open_failed_ = true;
        open_error_ = m.error();
        if (err) *err = to_error(m.error());
        return false;
    }
    open_failed_ = false;
    mgr_ = std::move(m.value());
    return true;
}

Manager* CoreBackend::mgr(ErrorInfo* err) {
    std::lock_guard<std::mutex> l(mu_);
    if (!open_locked(err)) return nullptr;
    return mgr_.get();
}

fs::path CoreBackend::log_path() {
    Manager* m = mgr(nullptr);
    return m ? m->where().manager_dir / "logs" / opt_.log_name : fs::path();
}

void CoreBackend::log(const std::string& line) {
    const fs::path p = log_path();
    if (p.empty()) return;
    const std::string text = scrub(line);
    std::lock_guard<std::mutex> l(log_mu_);
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    if (fs::exists(p, ec) && fs::file_size(p, ec) > (1u << 20)) fs::rename(p, p.string() + ".1", ec);   // one old copy, 1 MB each
    std::ofstream f(p, std::ios::app);
    f << format_stamp(unix_now()) << ' ' << text << '\n';
}

// --- setup ----------------------------------------------------------------------------------------------------------

SetupInfo CoreBackend::setup_info() {
    SetupInfo si;
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return si;
    const Locations& L = m->where();
    si.program_found = L.program_found;
    si.program_dir = path_to_utf8(L.program_dir);
    si.version = L.version;
    si.version_known = L.version_known;
    si.mods_supported = L.mods_supported;
    si.portable = L.portable;
    si.mods_dir = path_to_utf8(L.mods_dir);
    si.game_exe = L.exe_path.empty() ? std::string() : path_to_utf8(L.exe_path);
    si.mods_present = 0;
    for (const std::string& n : subfolder_names(L.mods_dir))
        if (n != kMergedModName) ++si.mods_present;   // the manager's own folder is not one of the player's mods
    si.game_dir = L.game_usrdir.empty() ? std::string() : path_to_utf8(L.game_usrdir);
    if (L.program_found) si.copies.push_back({si.program_dir, si.version, si.mods_supported, si.portable});
    return si;
}

SetupInfo CoreBackend::choose_program(const std::string& dir) {
    {
        std::lock_guard<std::mutex> l(mu_);
        queue_.reset();   // it refers to the manager
        if (mgr_) retired_.push_back(std::move(mgr_));   // a question to the internet may still be using it
        if (!dir.empty()) opt_.locate.program_dir = dir;
    }
    return setup_info();
}

bool CoreBackend::game_running() {
    Manager* m = mgr(nullptr);
    return m && m->game_running();
}

namespace {
// the combined folder the player is told about as a mod of its own: it has textures of two mods. Without any it is only a patch.
bool holds_textures(const ModInfo& m) {
    for (const ModFile& f : m.file_list) {
        const std::string low = ascii_lower(f.rel);
        for (const char* end : {".tpf", ".tpf.dcx"})
            if (low.size() > std::strlen(end) && low.compare(low.size() - std::strlen(end), std::string::npos, end) == 0) return true;
    }
    return false;
}
}  // namespace

// --- the library ----------------------------------------------------------------------------------------------------

std::string CoreBackend::library_stamp() {
    Manager* m = mgr(nullptr);
    if (!m) return {};
    const fs::path& dir = m->where().mods_dir;
    std::string s;
    auto add = [&s](const std::string& name, const fs::path& p) {
        std::error_code ec;
        const auto t = fs::last_write_time(p, ec);
        s += name + "|" + (ec ? std::string("-") : std::to_string(t.time_since_epoch().count())) + "\n";
    };
    for (const std::string& n : subfolder_names(dir)) add(n, dir / path_from_utf8(n));
    add("", dir / "load_order.txt");
    return s;
}

void CoreBackend::forget_missing() {
    if (Manager* m = mgr(nullptr))
        if (auto st = m->forget_missing(); !st.ok()) log("forget missing: " + st.error().message);
}

bool CoreBackend::load_library(LibraryView& out, ErrorInfo& err) {
    Manager* m = mgr(&err);
    if (!m) return false;
    // A built folder that holds only a compatibility patch is not listed, so a patch that no longer matches the mods (a folder
    // changed or deleted outside the window) is redone here: nothing the player cannot see stays out of date.
    bool patch_only = false;
    if (auto before = m->list(true); before.ok())
        for (const ModView& v : before.value())
            if (v.info.name == kMergedModName) patch_only = !holds_textures(v.info);
    if (patch_only && !combine_later_)
        if (auto mp = m->merge_plan(); mp.ok() && !mp->up_to_date) auto_merge(m);
    hidden_at_ = -1;
    auto list = m->list(true);
    if (!list.ok()) {
        err = to_error(list.error());
        return false;
    }
    auto cf = m->conflicts(true);
    // the same remarks the check makes about mods that hide each other's files (hidden textures / files, a stale combined pack)
    std::map<std::string, std::vector<ModHint>> hints;
    bool combine_due = false;
    if (auto mp = m->merge_plan(); mp.ok()) {
        combine_due = !mp->up_to_date && !combine_failed_;
        for (const HiddenContent& h : mp->hidden) {
            if (h.combinable) {   // about to be combined: nothing stays hidden
                if (!combine_due) hints[h.loser].push_back({"warning", "conflict.hidden_textures", h.message_pt.empty() ? h.message : h.message_pt, h.message});
                continue;
            }
            // one remark for each mod above, whatever it covers
            std::vector<ModHint>& of = hints[h.loser];
            auto it = std::find_if(of.begin(), of.end(), [&](const ModHint& x) { return x.other == h.winner; });
            if (it == of.end()) {
                of.push_back({"warning", "conflict.hidden_files", h.message_pt.empty() ? h.message : h.message_pt, h.message, h.winner});
                it = of.end() - 1;
            }
            if (h.same_picture) it->pictures = h.textures;
            else it->files = h.count;
            it->lock_on_mark = it->lock_on_mark || h.lock_on_mark;
        }
        if (mp->pair.state == "combined" && mp->merged_mod_present && mp->up_to_date) {
            for (const std::string& n : {mp->pair.archstones, mp->pair.ruler}) hints[n].push_back({"info", "pair.combined", kPairNotePt, kPairNoteEn});
        }
        if (mp->merged_mod_present && !mp->up_to_date && !combine_due)
            hints[kMergedModName].push_back({"warning", "merge.stale",
                "Os mods combinados n\xC3\xA3o batem mais com os mods (algum mudou). Eles s\xC3\xA3o refeitos na pr\xC3\xB3xima altera\xC3\xA7\xC3\xA3o.",
                "The combined mods do not match the mods any more."});
    }
    std::map<std::string, const FileConflict*> by_path;
    if (cf.ok())
        for (const auto& f : cf->files)
            if (!f.merged) by_path[f.path] = &f;   // merged files (docs/143 4d) have no loser

    out = LibraryView{};
    out.combine_due = combine_due;
    out.game_running = m->game_running();
    if (!out.game_running)   // while the game is open load_order.txt waits: a line without a folder may be a removal still to be written
        if (auto ov = m->order(); ov.ok() && !ov->profile.usable)
            for (const std::string& n : ov->dropped) {
                if (n == kMergedModName) continue;
                auto rp = m->reinstall_plan(n);
                out.gone.push_back({n, rp.ok() && rp->possible ? rp->how : std::string()});
            }
    if (auto pr = m->profile(); pr.ok() && pr->present) {
        out.profile.present = true;
        out.profile.usable = pr->usable;
        out.profile.file_name = path_to_utf8(pr->file.filename());
        out.profile.why_code = pr->why_code;
        out.profile.missing = pr->missing;
        for (const ProfileNative& n : pr->natives) out.profile.plugins.push_back({n.path, n.file_name, plugin_status_code(n.status)});
    }
    std::vector<InstalledMod> installed;
    for (const ModView& v : list.value()) installed.push_back({v.info.name, v.meta.source.catalog});
    const std::vector<IncompatibleRule> rules = catalog_incompatible(m->catalog_loaded());
    std::map<std::string, std::vector<ClashRow>> clashes;
    for (const IncompatiblePair& p : find_incompatible(installed, rules)) {
        const ModView &a = list.value()[p.first], &b = list.value()[p.second];
        const std::string above = p.above == 1 ? a.info.name : p.above == 2 ? b.info.name : std::string();
        clashes[a.info.name].push_back({b.info.name, p.why_pt, p.why_en, above});
        clashes[b.info.name].push_back({a.info.name, p.why_pt, p.why_en, above});
        const bool wrong = p.above == 2;   // the list is in load order: the first of the pair is the higher one
        if (a.info.enabled && b.info.enabled)
            for (const auto* x : {&a, &b}) {
                const std::string& other = x == &a ? b.info.name : a.info.name;
                hints[x->info.name].push_back({"warning", "mod.clash", "Este mod e \"" + other + "\" podem atrapalhar um ao outro. " + p.why_pt + (wrong ? " Deixe \"" + above + "\" acima na lista, sen\xC3\xA3o ele pode falhar." : std::string()),
                                               "This mod and \"" + other + "\" can get in each other's way. " + p.why_en + (wrong ? " Keep \"" + above + "\" higher in the list, or it may fail." : std::string())});
            }
    }
    constexpr size_t kMaxRows = 300;
    for (const ModView& v : list.value()) {
        if (v.info.name == kMergedModName && !holds_textures(v.info)) {   // the player manages no extra mod: only the note on both
            hidden_at_ = int(out.mods.size());
            continue;
        }
        ModRow r;
        r.name = v.info.name;
        r.on = v.info.enabled;
        r.queued = v.queued;
        out.any_queued = out.any_queued || v.queued;
        r.version = v.meta.version;
        r.source = source_label(v.meta.source, v.adopted);
        r.arrived = arrival_of(v.meta.source, v.adopted);
        if (r.arrived == "file")
            for (const char* ext : {".zip", ".7z", ".rar"})
                if (const std::string a = lower(v.meta.source.asset), e = ext; a.size() > e.size() && a.compare(a.size() - e.size(), e.size(), e) == 0) r.file_kind = e;
        r.online = v.info.online_ok();
        r.note = v.meta.note;
        r.catalog = v.meta.source.catalog;
        r.generated = v.meta.source.kind == "generated";
        r.options = v.meta.source.options;
        if (v.meta.source.kind == "randomizer" && r.options.compare(0, 5, "code=") == 0) r.rando_code = r.options.substr(5);
        r.extra = v.meta.source.extra;
        r.nexus_file_id = v.meta.source.nexus_file_id;
        r.nexus_mod_id = v.meta.source.nexus_mod_id;
        if (!v.meta.source.repo.empty()) r.page_url = "https://github.com/" + v.meta.source.repo;
        r.adapted = v.adapted;
        r.adapted_for = v.adapted_for;
        r.color = v.meta.color;
        r.group = v.meta.group;
        r.files = v.info.files;
        r.areas = v.info.areas;
        r.features = v.info.features;
        if (!r.online) {   // which of the files made it a gameplay mod (the first few the classifier kept), in words the window can use
            auto add = [&](const char* code) {
                if (std::find(r.why_offline.begin(), r.why_offline.end(), code) == r.why_offline.end()) r.why_offline.push_back(code);
            };
            for (const std::string& f : v.info.gameplay_samples) {
                std::string low;
                for (char c : f) low += (c >= 'A' && c <= 'Z') ? char(c + 32) : (c == '\\' ? '/' : c);
                if (low.rfind("map/", 0) == 0) add("maps");
                else if (low.rfind("param/", 0) == 0) add("params");
                else if (low.rfind("chr/", 0) == 0) add("chars");
                else if (low.rfind("obj/", 0) == 0) add("objects");
                else if (low.rfind("script/", 0) == 0) add("scripts");
                else add("other");
            }
            for (const std::string& f : v.info.features)
                if (f == "program" || f == "patches" || f == "plugin") add("program");
            if (r.why_offline.empty()) add("other");
        }
        r.program_problem = v.info.program_problem;
        r.outside = v.outside_mods;
        r.swatch = swatch_of(r.name);
        r.made_by_manager = r.name == kMergedModName;
        if (auto ht = hints.find(r.name); ht != hints.end()) r.hints = ht->second;
        if (auto cl = clashes.find(r.name); cl != clashes.end()) r.clash = cl->second;
        if (v.info.usable() && v.info.unread_files > 0) {
            std::string en, pt;
            for (const UnreadGroup& g : v.info.unread) {
                en += (en.empty() ? "" : "; ") + std::to_string(g.count) + " (" + g.reason + ")";
                pt += (pt.empty() ? "" : "; ") + std::to_string(g.count) + " (" + g.reason_pt + ")";
            }
            r.hints.push_back({"info", "mod.unread_files",
                               std::to_string(v.info.unread_files) + " arquivo(s) deste mod n\xC3\xA3o s\xC3\xA3o usados pelo jogo: " + pt + ". Eles n\xC3\xA3o mudam nada.",
                               std::to_string(v.info.unread_files) + " of its files are not used by the game: " + en + "."});
        }
        if (auto rp = m->reinstall_plan(r.name); rp.ok()) {
            r.reinstall_how = rp->possible ? rp->how : std::string();
            r.reinstall_why = rp->why;
        }
        if (v.info.problem != Problem::None) {
            r.problem = v.info.problem == Problem::FixIt && v.info.moves.empty() ? "fix_compressed" : problem_code(v.info.problem);
            r.reason = v.info.reason;
            r.can_fix = v.info.problem == Problem::FixIt;
            // why it does not load, in the analysis's words (a package made for another tool); only for the few mods that need attention
            if (auto cr = m->compat(v.info.folder); cr.ok()) r.compat = compat_info_of(cr.value());
        }
        if (v.meta.variants.size() > 1) {
            for (const auto& vr : v.meta.variants) r.variants.push_back(vr.label);
            r.variant = v.meta.variant;
        }
        if (cf.ok()) {
            auto it = cf->find(r.name);
            if (it != cf->mods.end()) {
                r.merged = int(it->merged);
                r.lose = int(it->loses.size());
                r.win = int(it->wins.size());
                std::set<std::string> beaten;   // the tag says how many MODS it goes in front of, not how many files
                for (const auto& f : cf->files)
                    if (!f.merged && f.winner == r.name)
                        for (const auto& pv : f.providers)
                            if (pv != r.name) beaten.insert(pv);
                r.win_mods = int(beaten.size());
                if (!it->loses.empty()) r.lose_to = it->loses.front().winner;
            }
        }
        // the conflict view: contested files first, then the rest, capped so a huge mod does not become a huge list
        std::vector<FileRow> contested, plain;
        for (const ModFile& f : v.info.file_list) {
            auto bp = by_path.find(lower(f.rel));
            FileRow row;
            row.path = f.rel;
            if (bp != by_path.end() && r.on) {
                const FileConflict& c = *bp->second;
                if (c.winner == r.name) {
                    row.other = c.providers.size() > 1 ? c.providers[1] : std::string();
                } else {
                    row.lost = true;
                    row.other = c.winner;
                }
                contested.push_back(std::move(row));
            } else if (plain.size() + contested.size() < kMaxRows) {
                plain.push_back(std::move(row));
            } else {
                ++r.files_hidden;
            }
        }
        std::stable_sort(contested.begin(), contested.end(), [](const FileRow& a, const FileRow& b) { return a.lost > b.lost; });
        r.file_rows = std::move(contested);
        for (auto& p : plain) {
            if (r.file_rows.size() >= kMaxRows) {
                ++r.files_hidden;
                continue;
            }
            r.file_rows.push_back(std::move(p));
        }
        out.mods.push_back(std::move(r));
    }
    for (ModRow& r : out.mods)
        if (!r.rando_code.empty())
            if (auto s = m->randomizer_state(); s.ok()) r.rando_above = s->above;
    // "Missing a mod": from what Nexus already answered, never the network. What Soulbrandt may already do is not flagged.
    if (auto issues = m->check_requirements(); issues.ok())
        for (const InstalledIssue& is : issues.value()) {
            std::vector<NeedLine> lines;
            bool lacking = false;
            for (const MissingRequirement& x : is.missing) {
                if (x.likely_covered) continue;
                lacking = true;
                lines.push_back({x.mod_id, x.name, x.installed_but_off ? "off" : "missing"});
            }
            if (!lacking) continue;
            for (const auto& [id, name] : is.present) lines.insert(lines.begin(), {id, name, "ok"});
            for (ModRow& row : out.mods)
                if (row.name == is.folder) row.needs = lines;
        }
    return true;
}

bool CoreBackend::auto_merge(Manager* m, const std::atomic<bool>* cancel) {
    // plug and play: when two mods change different textures of one pack, the manager makes the combined pack by itself, with no question
    // asked; nothing is written when no pack needs it, and an error here never fails the change the player asked for
    if (!m) return true;
    combine_later_ = false;
    auto r = m->merge_apply(make_ctx({}, cancel));
    combine_failed_ = !r.ok() && r.error().code != ErrorCode::Cancelled;
    if (!r.ok()) log("merge skipped: " + r.error().message);
    else if (r->action != MergeOutcome::Action::Nothing) log(std::string("merged textures ") + (r->action == MergeOutcome::Action::Built ? "built" : "removed"));
    return r.ok();
}

OpResult CoreBackend::settle_order(const std::atomic<bool>* cancel) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return {false, false, err};
    if (auto_merge(m, cancel))   // never again and again when it does not help
        if (auto mp = m->merge_plan(); mp.ok() && !mp->up_to_date) combine_failed_ = true;
    return {};
}

OpResult CoreBackend::set_enabled(const std::string& name, bool on) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return {false, false, err};
    OpResult r = to_result(m->set_enabled(name, on));
    if (r.ok) combine_later_ = true, combine_failed_ = false;   // the list first: load_library says when settle_order() is due
    return r;
}

OpResult CoreBackend::move(const std::string& name, int how, unsigned amount) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return {false, false, err};
    MoveSpec spec;
    spec.amount = amount;
    switch (how) {
        case 0: spec.kind = MoveSpec::Kind::Up; break;
        case 1: spec.kind = MoveSpec::Kind::Down; break;
        case 2: spec.kind = MoveSpec::Kind::Top; break;
        case 3: spec.kind = MoveSpec::Kind::Bottom; break;
        default:
            spec.kind = MoveSpec::Kind::ToIndex;
            if (hidden_at_ >= 0 && int(amount) >= hidden_at_) ++spec.amount;   // the list the window shows has one folder less
            break;
    }
    OpResult r = to_result(m->move(name, spec));
    if (r.ok) combine_later_ = true, combine_failed_ = false;
    return r;
}

OpResult CoreBackend::set_meta(const std::string& name, const MetaChange& c) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return {false, false, err};
    MetaPatch p;
    if (c.has_note) p.note = c.note;
    if (c.has_color) p.color = c.color;
    if (c.has_group) p.group = c.group;
    if (c.has_ignored) p.ignored_update_version = c.ignored_update;
    return to_result(m->set_meta(name, p));
}

// --- install and friends ---------------------------------------------------------------------------------------------

AnalysisResult CoreBackend::analyze(const std::string& archive_path) {
    AnalysisResult out;
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) {
        out.ok = false;
        out.error = err;
        return out;
    }
    auto an = m->analyze(path_from_utf8(archive_path));
    if (!an.ok()) {
        out.ok = false;
        out.error = to_error(an.error());
        log("analyze failed: " + out.error.message);
        return out;
    }
    out.suggested_name = an->suggested_name;
    out.needs_choice = an->needs_choice;
    out.loose = an->loose;
    for (const auto& v : an->variants) out.variants.push_back({v.index, v.label, v.files, v.bytes, v.kind == Kind::Look});
    std::error_code ec;
    out.compat = compat_info_of(an->compat);
    if (!an->conversion.kind.empty()) out.compat.blocks = false;   // Install builds it: nothing to stop
    out.already_installed = !out.suggested_name.empty() && fs::is_directory(m->where().mods_dir / path_from_utf8(out.suggested_name), ec);
    return out;
}

namespace {
OpResult outcome_result(const InstallOutcome& o) {
    OpResult r;
    r.name = o.name;
    r.enabled = o.enabled;
    r.queued = o.order_queued;
    r.profile_active = o.profile_active;
    r.warnings = o.warnings;
    for (const InstallNote& n : o.notes) r.install_notes.push_back({"note." + n.code, n.list});
    if (o.info.problem != Problem::None) {
        r.problem = o.info.problem == Problem::FixIt && o.info.moves.empty() ? "fix_compressed" : problem_code(o.info.problem);
        r.reason = o.info.reason;
    }
    return r;
}
}  // namespace

OpResult CoreBackend::install(const std::string& archive_path, const std::string& name, int variant, bool replace, const ProgressFn& progress,
                              const std::atomic<bool>* cancel) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return {false, false, err};
    InstallRequest rq;
    rq.archive = path_from_utf8(archive_path);
    rq.name = name;
    if (variant >= 0) rq.variant = variant;
    rq.replace = replace;
    rq.source.kind = "file";
    rq.source.asset = path_to_utf8(rq.archive.filename());
    auto res = m->install_archive(rq, make_ctx(progress, cancel));
    if (!res.ok()) return to_result(Status(res.error()));
    log("installed " + res->name);
    auto_merge(m);
    return outcome_result(res.value());
}

OpResult CoreBackend::switch_variant(const std::string& name, int variant, const ProgressFn& progress, const std::atomic<bool>* cancel) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return {false, false, err};
    auto res = m->switch_variant(name, variant, make_ctx(progress, cancel));
    if (!res.ok()) return to_result(Status(res.error()));
    auto_merge(m);
    return outcome_result(res.value());
}

OpResult CoreBackend::uninstall(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return {false, false, err};
    OpResult r = to_result(m->uninstall(name, make_ctx(progress, cancel)));
    r.name = name;
    if (r.ok) auto_merge(m);
    return r;
}

RandoInfo CoreBackend::randomizer_info() {
    RandoInfo out;
    ErrorInfo err;
    if (Manager* m = mgr(&err))
        if (auto s = m->randomizer_state(); s.ok()) out = {s->installed, s->foreign, s->code_text};
    return out;
}

// The randomizer's failures in the window's own words (code 80 = show the sentence as it is).
static ErrorInfo random_error(const Diagnostic& d) {
    ErrorInfo e;
    e.code = 80;
    e.subject = kRandomizerModName;
    e.message = d.message;
    if (d.code == ErrorCode::Unsupported)
        e.detail_pt = "O Item Randomizer s\xC3\xB3 funciona com a vers\xC3\xA3o norte-americana do jogo (BLUS30443). Nada foi mudado.";
    else if (d.code == ErrorCode::GameFilesMissing)
        e.detail_pt = "O Mod Manager n\xC3\xA3o achou os arquivos do seu jogo. Abra o Soulbrandt uma vez, termine a configura\xC3\xA7\xC3\xA3o e tente de novo.";
    else if (d.code == ErrorCode::AlreadyExists)
        e.detail_pt = "J\xC3\xA1 existe um mod chamado Item Randomizer que n\xC3\xA3o foi feito pelo Mod Manager. Desinstale ou renomeie a pasta dele.";
    else
        e.detail_pt = "N\xC3\xA3o foi poss\xC3\xADvel randomizar / embaralhar os itens. Nada foi mudado.";
    return e;
}

OpResult CoreBackend::randomizer_apply(const std::string& code, const ProgressFn& progress, const std::atomic<bool>* cancel) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return {false, false, err};
    OpResult out;
    auto parsed = rando_code_parse(code);
    auto r = parsed.ok() ? m->randomizer_apply(parsed.value(), true, make_ctx(progress, cancel)) : Result<RandoOutcome>(parsed.error());
    if (!r.ok()) {
        out.ok = false;
        out.cancelled = r.error().code == ErrorCode::Cancelled;
        out.error = r.error().code == ErrorCode::GameRunning ? to_error(r.error()) : random_error(r.error());
        return out;
    }
    out.name = r->install.name;
    out.enabled = r->install.enabled;
    out.queued = r->install.order_queued;
    out.profile_active = r->install.profile_active;
    for (const RandoOtherMod& o : r->others) out.notes.push_back(o.name);
    auto_merge(m);
    return out;
}

bool CoreBackend::randomizer_spoiler(std::vector<RandoRow>& out, ErrorInfo& err) {
    Manager* m = mgr(&err);
    if (!m) return false;
    auto r = m->randomizer_spoiler();
    if (!r.ok()) {
        err = random_error(r.error());
        return false;
    }
    out.clear();
    for (const RandoSpoiler& s : r.value()) out.push_back({s.kind, s.item, s.before, s.where});
    return true;
}

OpResult CoreBackend::fix(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return {false, false, err};
    OpResult r = to_result(m->fix(name, make_ctx(progress, cancel)));
    r.name = name;
    if (r.ok) auto_merge(m);
    return r;
}

OpResult CoreBackend::reinstall(const std::string& name, const ProgressFn& progress, const std::atomic<bool>* cancel) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return {false, false, err};
    auto res = m->reinstall(name, make_ctx(progress, cancel));
    if (!res.ok()) return to_result(Status(res.error()));
    log("reinstalled " + res->name);
    auto_merge(m);
    return outcome_result(res.value());
}

OpResult CoreBackend::update(const std::string& name, bool allow_unverified, const ProgressFn& progress, const std::atomic<bool>* cancel) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return {false, false, err};
    auto res = m->update_mod(name, allow_unverified, make_ctx(progress, cancel));
    if (!res.ok()) {
        OpResult out = to_result(Status(res.error()));
        out.related = res.error().related;
        if (res.error().code == ErrorCode::NexusNeedsWebsite)   // the queue and its window take it from here
            if (auto rq = m->nexus_update_request(name); rq.ok()) out.manual.push_back(nexus_ui_request(rq.value()));
        return out;
    }
    log("updated " + res->name);
    auto_merge(m);
    return outcome_result(res.value());
}

// --- restore ---------------------------------------------------------------------------------------------------------

namespace {
std::vector<OrderEntry> point_order(const fs::path& manager_dir, const std::string& id) {
    auto text = read_text_file(manager_dir / "restore" / path_from_utf8(id) / "load_order.txt");
    if (!text.ok()) return {};
    return parse_load_order(text.value()).entries;
}
}  // namespace

bool CoreBackend::restore_list(std::vector<RestoreRow>& out, ErrorInfo& err) {
    Manager* m = mgr(&err);
    if (!m) return false;
    auto pts = m->restore_points();
    if (!pts.ok()) {
        err = to_error(pts.error());
        return false;
    }
    out.clear();
    for (auto it = pts->rbegin(); it != pts->rend(); ++it) {   // newest first
        RestoreRow r;
        r.id = it->id;
        r.label = it->label;
        r.reason = it->reason;
        r.created_unix = it->created_unix;
        r.automatic = it->reason != "manual";
        r.mods = int(it->folders.size());
        std::set<std::string> present;
        for (const auto& f : it->folders) present.insert(f.name);
        for (const auto& e : point_order(m->where().manager_dir, it->id))
            if (e.on && present.count(e.name)) ++r.on;
        out.push_back(std::move(r));
    }
    return true;
}

bool CoreBackend::restore_diff(const std::string& id, std::vector<DiffRow>& out, ErrorInfo& err) {
    Manager* m = mgr(&err);
    if (!m) return false;
    auto pts = m->restore_points();
    if (!pts.ok()) {
        err = to_error(pts.error());
        return false;
    }
    const RestorePoint* point = nullptr;
    for (const auto& p : pts.value())
        if (p.id == id) point = &p;
    if (!point) {
        err = {int(ErrorCode::RestorePointNotFound), id, "That restore point is gone.", ""};
        return false;
    }
    auto now = m->list(false);
    if (!now.ok()) {
        err = to_error(now.error());
        return false;
    }
    HashCache cache(m->where().manager_dir / "hashcache-ui.json");
    std::map<std::string, std::pair<std::string, bool>> current;   // name -> (hash, on)
    for (const ModView& v : now.value()) {
        auto t = cache.tree(v.info.folder, v.info.name);
        current[v.info.name] = {t.ok() ? t->tree_hash : std::string(), v.info.enabled};
    }
    cache.save();
    std::map<std::string, bool> then_on;
    for (const auto& e : point_order(m->where().manager_dir, id)) then_on[e.name] = e.on;
    out.clear();
    std::vector<DiffRow> same;
    std::set<std::string> in_point;
    for (const auto& f : point->folders) {
        in_point.insert(f.name);
        auto c = current.find(f.name);
        const bool was_on = then_on.count(f.name) ? then_on[f.name] : false;
        if (c == current.end()) {
            out.push_back({'+', f.name, "diff.back"});
        } else if (c->second.first != f.tree_hash) {
            out.push_back({'~', f.name, "diff.other_version"});
        } else if (c->second.second != was_on) {
            out.push_back({'~', f.name, was_on ? "diff.turns_on" : "diff.turns_off"});
        } else {
            same.push_back({'=', f.name, "diff.same"});
        }
    }
    for (const auto& [name, st] : current)
        if (!in_point.count(name)) out.push_back({'-', name, "diff.gone"});
    out.insert(out.end(), same.begin(), same.end());
    return true;
}

OpResult CoreBackend::restore_create(const std::string& label, const ProgressFn& progress) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return {false, false, err};
    auto r = m->create_restore_point(label, make_ctx(progress, nullptr));
    if (!r.ok()) return to_result(Status(r.error()));
    return {};
}

OpResult CoreBackend::restore_delete(const std::vector<std::string>& ids) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return {false, false, err};
    if (auto st = m->delete_restore_points(ids); !st.ok()) return to_result(st);
    return {};
}

OpResult CoreBackend::restore_apply(const std::string& id, const ProgressFn& progress, const std::atomic<bool>* cancel) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return {false, false, err};
    auto r = m->apply_restore_point(id, make_ctx(progress, cancel));
    if (!r.ok()) return to_result(Status(r.error()));
    auto_merge(m);
    return {};
}

// --- report -----------------------------------------------------------------------------------------------------------

bool CoreBackend::report_set(ReportSet& out) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return false;
    auto c = m->export_collection("My game", std::string());
    Collection current;
    if (c.ok()) current = std::move(c.value());   // an error here means there are no mods
    out = make_report_set(std::move(current), read_recent_collections(path_to_utf8(m->where().manager_dir / "recent-collections.json")));
    return true;
}

void CoreBackend::remember_collection(const std::string& file_text) {
    if (Manager* m = mgr(nullptr)) remember_recent_collection(path_to_utf8(m->where().manager_dir / "recent-collections.json"), file_text);
}

OpResult CoreBackend::make_report(const std::string& out_path, const std::string& mods_in_use) {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return {false, false, err};
    const Locations& L = m->where();

    std::ostringstream info, mods, conflicts, check;
    info << "Demon's Souls Mod Manager " << opt_.app_version << "\n";
    info << "Created: " << format_stamp(unix_now()) << " (UTC)\n";
    info << "Soulbrandt: " << (L.program_found ? (L.version.empty() ? "version unknown" : L.version) : "not found") << (L.portable ? " (portable)" : "") << "\n";
    info << "Soulbrandt folder: " << path_to_utf8(L.program_dir) << "\n";
    info << "Mods folder: " << path_to_utf8(L.mods_dir) << "\n";
    info << "Game running: " << (m->game_running() ? "yes" : "no") << "\n";
    if (auto pr = m->profile(); pr.ok() && pr->present)
        info << "Mod profile: " << path_to_utf8(pr->file.filename()) << (pr->usable ? " (used: the game ignores load_order.txt)" : " (not used: " + pr->why_not + ")")
             << ", natives: " << pr->natives.size() << "\n";

    auto list = m->list(false);
    if (list.ok()) {
        size_t n = 0;
        for (const ModView& v : list.value()) {
            mods << ++n << ". [" << (v.info.enabled ? "on " : "off") << "] " << v.info.name << "  version=" << (v.meta.version.empty() ? "-" : v.meta.version)
                 << "  source=" << (v.adopted ? "folder" : v.meta.source.kind) << "  " << (v.info.online_ok() ? "online-ok" : "gameplay(offline)")
                 << "  files=" << v.info.files;
            if (v.info.problem != Problem::None) mods << "  problem=" << problem_code(v.info.problem) << " (" << v.info.reason << ")";
            if (v.queued) mods << "  queued";
            if (!v.info.features.empty()) {
                mods << "  brings=";
                for (size_t i = 0; i < v.info.features.size(); ++i) mods << (i ? "," : "") << v.info.features[i];
            }
            mods << "\n";
        }
    } else {
        mods << "(could not list: " << list.error().message << ")\n";
    }
    auto cf = m->conflicts(true);
    if (cf.ok()) {
        conflicts << cf->files.size() << " contested files\n";
        for (const auto& f : cf->files) {
            conflicts << f.path << "  winner=" << f.winner << "  providers=";
            for (size_t i = 0; i < f.providers.size(); ++i) conflicts << (i ? ", " : "") << f.providers[i];
            conflicts << "\n";
        }
    }
    auto ck = m->check();
    if (ck.ok())
        for (const auto& i : ck->issues) check << i.severity << " " << i.code << " [" << i.subject << "] " << i.message << "\n";
    if (check.str().empty()) check << "no issues\n";

    mz_zip_archive zip{};
    const fs::path out = path_from_utf8(out_path);
    if (!mz_zip_writer_init_file(&zip, out.string().c_str(), 0))
        return to_result(Status(make_error(ErrorCode::IoError, out_path, "I could not create the report file there.", "Choose another folder.")));
    auto add = [&](const std::string& name, const std::string& body) {
        const std::string data = redact_user(scrub(body), redact_set_of_this_pc());
        mz_zip_writer_add_mem(&zip, name.c_str(), data.data(), data.size(), MZ_DEFAULT_LEVEL);
    };
    auto add_file = [&](const std::string& name, const fs::path& p) {
        auto t = desmm::read_text_file(p, 4u << 20);
        if (t.ok()) add(name, t.value());
    };
    add("report.txt", info.str());
    add("mods.txt", mods.str());
    if (!mods_in_use.empty()) add("collection-code.txt", mods_in_use);
    add("conflicts.txt", conflicts.str());
    add("check.txt", check.str());
    add_file("load_order.txt", L.mods_dir / kOrderFileName);
    add_file("state.json", L.manager_dir / "state.json");
    add_file("ui.log", log_path());
    const bool ok = mz_zip_writer_finalize_archive(&zip) && mz_zip_writer_end(&zip);
    if (!ok) return to_result(Status(make_error(ErrorCode::IoError, out_path, "I could not finish writing the report file.", "Choose another folder.")));
    return {};
}

// --- game and folders ----------------------------------------------------------------------------------------------------

OpResult CoreBackend::launch_game() {
    ErrorInfo err;
    Manager* m = mgr(&err);
    if (!m) return {false, false, err};
    const Locations& L = m->where();
    if (L.exe_path.empty()) return to_result(Status(make_error(ErrorCode::SoulbrandtNotFound, "", "Soulbrandt.exe was not found.", "Choose the Soulbrandt folder again.")));
    if (m->game_running()) return to_result(Status(make_error(ErrorCode::GameRunning, "play", "Soulbrandt is already running.", "")));
    if (combine_later_) auto_merge(m);   // the game starts with what the list shows
    if (!launch_detached(L.exe_path, L.program_dir))
        return to_result(Status(make_error(ErrorCode::IoError, path_to_utf8(L.exe_path), "Windows would not start Soulbrandt.", "Try starting it from its folder.")));
    return {};
}

void CoreBackend::open_mods_folder() {
    if (Manager* m = mgr(nullptr)) {
        std::error_code ec;
        fs::create_directories(m->where().mods_dir, ec);
        open_folder(m->where().mods_dir);
    }
}

FolderListing CoreBackend::list_folder(const std::string& path) {
    FolderListing out;
    out.path = path;
    std::error_code ec;
    if (path.empty()) {   // the drives
#ifdef _WIN32
        for (char d = 'A'; d <= 'Z'; ++d) {
            const std::string root = std::string(1, d) + ":\\";
            if (fs::exists(path_from_utf8(root), ec)) out.names.push_back(std::string(1, d) + ":");
        }
#else
        out.names.push_back("/");
#endif
        return out;
    }
    fs::path p = path_from_utf8(path);
    if (p.has_parent_path() && p.parent_path() != p) out.parent = path_to_utf8(p.parent_path());
    for (fs::directory_iterator it(p, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_directory(e2)) continue;
        const std::string n = path_to_utf8(it->path().filename());
        if (n.empty() || n[0] == '.' || n[0] == '$') continue;
        out.names.push_back(n);
    }
    std::sort(out.names.begin(), out.names.end(), [](const std::string& a, const std::string& b) {
        std::string x = a, y = b;
        for (char& c : x) c = char(std::tolower((unsigned char)c));
        for (char& c : y) c = char(std::tolower((unsigned char)c));
        return x < y;
    });
    if (out.names.size() > 400) out.names.resize(400);
    return out;
}

std::string CoreBackend::downloads_dir() { return path_to_utf8(opt_.downloads.empty() ? downloads_folder() : opt_.downloads); }

std::vector<LocalFile> CoreBackend::list_downloads(int days) {
    std::vector<LocalFile> out;
    const fs::path dir = downloads_folder();
    std::error_code ec;
    if (dir.empty() || !fs::is_directory(dir, ec)) return out;
    const auto now = fs::file_time_type::clock::now();
    for (fs::directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code e2;
        if (!it->is_regular_file(e2)) continue;
        std::string ext = path_to_utf8(it->path().extension());
        for (char& c : ext) c = char(std::tolower((unsigned char)c));
        if (ext != ".zip" && ext != ".7z" && ext != ".rar" && ext != ".bmod") continue;
        const auto when = fs::last_write_time(it->path(), e2);
        if (e2) continue;
        const auto age = std::chrono::duration_cast<std::chrono::hours>(now - when).count();
        if (age > int64_t(days) * 24) continue;
        if (path_to_utf8(it->path().filename()).rfind("desmm-relatorio-", 0) == 0) continue;   // our own problem report
        LocalFile f;
        f.path = path_to_utf8(it->path());
        f.name = path_to_utf8(it->path().filename());
        f.size = it->file_size(e2);
        f.modified_unix = int64_t(std::time(nullptr)) - age * 3600;
        out.push_back(std::move(f));
    }
    std::sort(out.begin(), out.end(), [](const LocalFile& a, const LocalFile& b) { return a.modified_unix > b.modified_unix; });
    if (out.size() > 60) out.resize(60);
    return out;
}

void CoreBackend::reveal_in_folder(const std::string& path) { reveal_file(path_from_utf8(path)); }

void CoreBackend::open_mod_folder(const std::string& name) {
    if (Manager* m = mgr(nullptr)) open_folder(m->where().mods_dir / path_from_utf8(name));
}

std::string CoreBackend::art_dir() {
    Manager* m = mgr(nullptr);
    return m ? path_to_utf8(m->where().manager_dir / "art") : std::string();
}

std::string CoreBackend::program_version() {
    Manager* m = mgr(nullptr);
    return m ? m->where().version : std::string();
}

}  // namespace desmm::ui
