// SPDX-License-Identifier: MIT
#include "desmm/updates.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>

#include "desmm/download.hpp"
#include "desmm/json.hpp"
#include "desmm/platform.hpp"
#include "desmm/process_lock.hpp"
#include "desmm/sha256.hpp"
#include "desmm/util.hpp"
#include "desmm/version.hpp"
#include "desmm/zip_reader.hpp"

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#endif

namespace fs = std::filesystem;

namespace desmm::updates {

// --- addresses -------------------------------------------------------------------------------------------------------

bool valid_test_base(const std::string& url) {
    const std::string p = "http://127.0.0.1:";
    if (url.size() <= p.size() || url.size() > p.size() + 5 || url.compare(0, p.size(), p) != 0) return false;
    return std::all_of(url.begin() + p.size(), url.end(), [](char c) { return c >= '0' && c <= '9'; });
}

bool allowed_url(const std::string& url, const Server& server) {
    if (!server.test_base.empty())   // the end-to-end checks: that loopback server and nothing else
        return valid_test_base(server.test_base) && url.compare(0, server.test_base.size() + 1, server.test_base + "/") == 0;
    const std::string https = "https://";
    if (url.compare(0, https.size(), https) != 0) return false;
    const size_t end = url.find_first_of("/?#", https.size());
    std::string host = ascii_lower(url.substr(https.size(), end == std::string::npos ? std::string::npos : end - https.size()));
    if (host.find('@') != std::string::npos) return false;
    if (const size_t colon = host.find(':'); colon != std::string::npos) {
        if (host.substr(colon) != ":443") return false;
        host.resize(colon);
    }
    if (host == "github.com" || host == "api.github.com") return true;
    const std::string cdn = ".githubusercontent.com";
    return host.size() > cdn.size() && host.compare(host.size() - cdn.size(), cdn.size(), cdn) == 0;
}

Status GuardedHttp::get(const HttpRequest& rq, const HttpCallbacks& cb) {
    auto refused = [&] { return make_error(ErrorCode::InsecureUrl, rq.url.substr(0, 120), "That address is not one this program updates from.", ""); };
    if (!allowed_url(rq.url, server_)) return refused();
    bool bad = false;
    HttpCallbacks guarded = cb;
    guarded.on_head = [&](const HttpHead& h) {
        if (!h.final_url.empty() && !allowed_url(h.final_url, server_)) {
            bad = true;
            return false;
        }
        return !cb.on_head || cb.on_head(h);
    };
    Status st = inner_.get(rq, guarded);
    if (bad) return refused();
    return st;
}

// --- releases --------------------------------------------------------------------------------------------------------

Result<std::vector<ReleaseInfo>> fetch_releases(IHttpClient& http, const Server& server, const std::string& repo) {
    if (!valid_github_repo(repo)) return make_error(ErrorCode::InvalidArgument, repo, "Not a repository name.", "");
    HttpRequest rq;
    // 100, not the default 30: Soulbrandt's repository publishes other things under other tags, which must not hide the game's
    rq.url = server.api_base() + "/repos/" + repo + "/releases?per_page=100";
    rq.headers = {{"Accept", "application/vnd.github+json"}, {"X-GitHub-Api-Version", "2022-11-28"}};
    rq.timeout_ms = 15000;
    std::string body;
    int status = 0;
    HttpCallbacks cb;
    cb.on_head = [&](const HttpHead& h) {
        status = h.status;
        return h.status == 200;
    };
    cb.on_data = [&](const void* d, size_t n) {
        body.append(static_cast<const char*>(d), n);
        return body.size() < (16u << 20);
    };
    if (auto st = http.get(rq, cb); !st.ok()) return st.error();
    if (status != 200) return make_error(ErrorCode::HttpStatus, repo, "GitHub answered with error " + std::to_string(status) + ".", "Try again later.");
    return parse_github_releases(body, repo);
}

std::string stable_version_of_tag(const std::string& tag) {
    size_t i = !tag.empty() && (tag[0] == 'v' || tag[0] == 'V') ? 1 : 0;
    const std::string v = tag.substr(i);
    if (v.empty() || v.size() > 40 || !std::isdigit((unsigned char)v.front()) || !std::isdigit((unsigned char)v.back())) return "";
    for (char c : v)
        if (!std::isdigit((unsigned char)c) && c != '.') return "";
    return v;
}

std::optional<GameRelease> newest_soulbrandt(const std::vector<ReleaseInfo>& releases) {
    std::optional<GameRelease> best;
    for (const ReleaseInfo& r : releases) {
        if (r.draft || r.prerelease || r.tag.empty() || (r.tag[0] != 'v' && r.tag[0] != 'V')) continue;
        const std::string v = stable_version_of_tag(r.tag);
        if (v.empty() || (best && !is_newer_version(v, best->version))) continue;
        best = GameRelease{v, std::string("https://github.com/") + kSoulbrandtRepo + "/releases/tag/" + r.tag};
    }
    return best;
}

bool newer_than_tested(const std::string& installed) { return is_newer_version(installed, kSoulbrandtTested); }

Result<Manifest> parse_manifest(const std::string& text) {
    auto bad = [] { return make_error(ErrorCode::NetworkError, kManifestName, "The update's description could not be understood.", ""); };
    auto j = Json::parse(text, 256u << 10);
    if (!j.ok() || !j->is_object() || j->int_or("schema") != 1) return bad();
    Manifest m;
    m.version = stable_version_of_tag(j->str("version"));
    m.file = j->str("file");
    m.size = uint64_t(std::max<int64_t>(0, j->int_or("size")));
    m.sha256 = ascii_lower(j->str("sha256"));
    bool name_ok = m.file.size() > 4 && m.file.size() <= 120 && m.file[0] != '.' && ascii_lower(m.file.substr(m.file.size() - 4)) == ".zip";
    for (char c : m.file) name_ok = name_ok && (std::isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_');
    if (m.version.empty() || !name_ok || !m.size || m.size > (1ull << 30) || !is_sha256_hex(m.sha256)) return bad();
    if (const Json* notes = j->get("notes"); notes && notes->is_object()) {
        auto lines = [&](const char* lang, std::vector<std::string>& out) {
            const Json* a = notes->get(lang);
            if (!a || !a->is_array()) return;
            for (const Json& e : a->array)
                if (e.is_string() && !e.string.empty() && e.string.size() <= 300 && out.size() < 20) out.push_back(e.string);
        };
        lines("en", m.notes_en);
        lines("pt-BR", m.notes_pt);
    }
    return m;
}

Result<std::optional<ManagerRelease>> find_manager_update(IHttpClient& http, const Server& server, const std::string& current) {
    auto list = fetch_releases(http, server, kManagerRepo);
    if (!list.ok()) return list.error();
    const ReleaseInfo* best = nullptr;
    std::string best_version;
    for (const ReleaseInfo& r : list.value()) {
        if (r.draft || r.prerelease) continue;
        const std::string v = stable_version_of_tag(r.tag);
        if (v.empty() || !is_newer_version(v, current) || (best && !is_newer_version(v, best_version))) continue;
        if (std::none_of(r.assets.begin(), r.assets.end(), [](const ReleaseAsset& a) { return a.name == kManifestName; })) continue;
        best = &r;
        best_version = v;
    }
    if (!best) return std::optional<ManagerRelease>{};
    std::string manifest_url;
    for (const ReleaseAsset& a : best->assets)
        if (a.name == kManifestName) manifest_url = a.url;
    HttpRequest rq;
    rq.url = manifest_url;
    rq.timeout_ms = 15000;
    std::string body;
    int status = 0;
    HttpCallbacks cb;
    cb.on_head = [&](const HttpHead& h) {
        status = h.status;
        return h.status == 200;
    };
    cb.on_data = [&](const void* d, size_t n) {
        body.append(static_cast<const char*>(d), n);
        return body.size() < (256u << 10);
    };
    if (auto st = http.get(rq, cb); !st.ok()) return st.error();
    if (status != 200) return make_error(ErrorCode::HttpStatus, kManifestName, "The update's description could not be downloaded.", "Try again later.");
    auto m = parse_manifest(body);
    if (!m.ok()) return m.error();
    if (compare_versions(m->version, best_version) != 0) return make_error(ErrorCode::NetworkError, kManifestName, "The update's description does not match its release.", "");
    ManagerRelease out;
    out.manifest = m.value();
    for (const ReleaseAsset& a : best->assets)
        if (a.name == out.manifest.file) out.url = a.url;
    if (out.url.empty()) return make_error(ErrorCode::AssetNotFound, out.manifest.file, "The release has no package.", "");
    out.page_url = std::string("https://github.com/") + kManagerRepo + "/releases/tag/" + best->tag;
    return std::optional<ManagerRelease>{std::move(out)};
}

// --- the folder -------------------------------------------------------------------------------------------------------

fs::path work_dir(const fs::path& program_dir) { return program_dir / ".update"; }

namespace {

constexpr uint64_t kMargin = 16ull << 20;

fs::path journal_path(const fs::path& dir) { return work_dir(dir) / "journal.json"; }
fs::path lock_path(const fs::path& dir) { return work_dir(dir) / "apply.lock"; }
fs::path started_path(const fs::path& dir) { return work_dir(dir) / "started"; }

/// A path from the journal or a package, joined only when it stays inside.
bool safe_rel(const std::string& rel) {
    if (rel.empty() || rel.size() > 240 || rel.front() == '/' || rel.find('\\') != std::string::npos || rel.find(':') != std::string::npos) return false;
    size_t at = 0;
    while (at <= rel.size()) {
        const size_t e = std::min(rel.find('/', at), rel.size());
        const std::string part = rel.substr(at, e - at);
        if (part.empty() || part == "." || part == "..") return false;
        at = e + 1;
    }
    return true;
}

/// Only the program's own kinds of files may be in a package: never anything of the player's.
bool package_path_allowed(const std::string& rel) {
    if (!safe_rel(rel)) return false;
    const std::string low = ascii_lower(rel);
    const size_t slash = low.find('/');
    const std::string leaf = low.substr(low.find_last_of('/') == std::string::npos ? 0 : low.find_last_of('/') + 1);
    for (const char* never : {"settings.txt", "portable.txt", "nexus.key", "nexus.session", "load_order.txt", "state.json"})
        if (leaf == never) return false;
    if (slash != std::string::npos) {
        const std::string top = low.substr(0, slash);
        return top == "assets" || top == "fixtures" || top == "docs" || top == "licenses";
    }
    for (const char* ext : {".exe", ".dll", ".txt", ".md"})
        if (low.size() > std::strlen(ext) && low.compare(low.size() - std::strlen(ext), std::string::npos, ext) == 0) return true;
    return low == "license" || low == "notice";
}

bool is_x64_program(const fs::path& file) {
    std::ifstream f(file, std::ios::binary);
    unsigned char dos[64] = {};
    if (!f.read(reinterpret_cast<char*>(dos), sizeof dos) || dos[0] != 'M' || dos[1] != 'Z') return false;
    const uint32_t at = uint32_t(dos[60]) | uint32_t(dos[61]) << 8 | uint32_t(dos[62]) << 16 | uint32_t(dos[63]) << 24;
    unsigned char pe[6] = {};
    if (at > (1u << 20) || !f.seekg(at) || !f.read(reinterpret_cast<char*>(pe), sizeof pe)) return false;
    return pe[0] == 'P' && pe[1] == 'E' && pe[2] == 0 && pe[3] == 0 && pe[4] == 0x64 && pe[5] == 0x86;
}

/// Renames `from` over `to` in one step. A running program cannot be replaced, only renamed: then it is moved aside first.
bool replace_file(const fs::path& from, const fs::path& to, const fs::path& aside_dir) {
    if (rename_retry(from, to).ok()) return true;
    std::error_code ec;
    if (!fs::exists(to, ec)) return false;
    fs::create_directories(aside_dir, ec);
    for (int i = 0; i < 100; ++i) {
        const fs::path aside = aside_dir / ("aside-" + std::to_string(i));
        if (fs::exists(aside, ec)) continue;
        fs::rename(to, aside, ec);
        if (ec) return false;
        if (rename_retry(from, to).ok()) return true;
        fs::rename(aside, to, ec);
        return false;
    }
    return false;
}

bool same_content(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    if (!fs::exists(a, ec) || !fs::exists(b, ec) || fs::file_size(a, ec) != fs::file_size(b, ec)) return false;
    auto x = sha256_file(a), y = sha256_file(b);
    return x.ok() && y.ok() && x.value() == y.value();
}

/// True when nothing holds the file in a way that would stop it being replaced.
bool can_replace(const fs::path& file) {
#ifdef _WIN32
    HANDLE h = CreateFileW(file.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    const DWORD attr = GetFileAttributesW(file.c_str());
    return attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_READONLY);
#else
    (void)file;
    return true;
#endif
}

StageResult fail(Fail f, std::string detail) { return {f, std::move(detail)}; }

uint64_t free_bytes(const StageOptions& o) {
    if (o.free_space) return o.free_space(o.program_dir);
    std::error_code ec;
    const auto s = fs::space(o.program_dir, ec);
    return ec ? ~0ull : uint64_t(s.available);
}

}  // namespace

bool folder_writable(const fs::path& program_dir) {
    std::error_code ec;
    const fs::path work = work_dir(program_dir);
    fs::create_directories(work, ec);
    const fs::path probe = work / "probe";
    {
        std::ofstream f(probe, std::ios::binary | std::ios::trunc);
        if (!f || !(f << "ok") || !f.flush()) return false;
    }
    fs::remove(probe, ec);
    // the program's own folder too: the swap renames files there
    const fs::path top = program_dir / ".update-probe";
    {
        std::ofstream f(top, std::ios::binary | std::ios::trunc);
        if (!f) return false;
    }
    fs::remove(top, ec);
    return !ec;
}

std::optional<Journal> read_journal(const fs::path& program_dir) {
    auto text = read_text_file(journal_path(program_dir), 1u << 20);
    if (!text.ok()) return std::nullopt;
    auto j = Json::parse(text.value());
    if (!j.ok() || !j->is_object()) return std::nullopt;
    Journal out;
    out.state = j->str("state");
    out.from = j->str("from");
    out.to = j->str("to");
    out.exe_name = j->str("exe", "desmm-ui.exe");
    if (!safe_rel(out.exe_name) || out.exe_name.find('/') != std::string::npos) return std::nullopt;
    if (const Json* a = j->get("files"); a && a->is_array())
        for (const Json& e : a->array) {
            const std::string p = e.str("path");
            if (!safe_rel(p)) return std::nullopt;
            out.files.emplace_back(p, e.bool_or("existed"));
        }
    if (const Json* a = j->get("relaunch"); a && a->is_array())
        for (const Json& e : a->array)
            if (e.is_string()) out.relaunch.push_back(e.string);
    return out;
}

bool write_journal(const fs::path& program_dir, const Journal& journal) {
    Json j = Json::object_();
    j.set("state", journal.state).set("from", journal.from).set("to", journal.to).set("exe", journal.exe_name);
    Json files = Json::array_();
    for (const auto& [p, existed] : journal.files) {
        Json e = Json::object_();
        e.set("path", p).set("existed", existed);
        files.push(std::move(e));
    }
    j.set("files", std::move(files));
    Json args = Json::array_();
    for (const std::string& a : journal.relaunch) args.push(a);
    j.set("relaunch", std::move(args));
    return write_file_atomic(journal_path(program_dir), j.dump(1)).ok();
}

// --- staging ----------------------------------------------------------------------------------------------------------

StageResult stage_package(const fs::path& zip, const Manifest& manifest, const StageOptions& opt, const StageProgress& progress,
                          const std::atomic<bool>* cancel) {
    auto cancelled = [&] { return cancel && cancel->load(); };
    if (cancelled()) return fail(Fail::Cancelled, "cancelled");
    if (!is_newer_version(manifest.version, opt.current_version)) return fail(Fail::Package, "not newer than the version running");
    std::error_code ec;
    if (progress) progress("verify", 0, manifest.size);
    if (fs::file_size(zip, ec) != manifest.size || ec) return fail(Fail::Damaged, "the package is not the announced size");
    auto hash = sha256_file(zip);
    if (!hash.ok() || hash.value() != manifest.sha256) return fail(Fail::Damaged, "the package's SHA-256 does not match");
    auto archive = ZipArchive::open(zip);
    if (!archive.ok()) return fail(Fail::Package, archive.error().message);
    bool has_exe = false;
    for (const std::string& p : archive->file_paths()) {
        if (!package_path_allowed(p)) return fail(Fail::Package, "the package holds a file it may not replace: " + p);
        has_exe = has_exe || ascii_lower(p) == "desmm-ui.exe";
    }
    if (!has_exe) return fail(Fail::Package, "the package has no desmm-ui.exe");
    // room for the new files and for copies of the ones they replace
    if (free_bytes(opt) < archive->total_uncompressed_size() * 2 + kMargin) return fail(Fail::Space, "not enough free disk space to unpack");
    const fs::path fresh = work_dir(opt.program_dir) / "new";
    if (!remove_all_quiet(fresh)) return fail(Fail::Busy, "an older unpacked update could not be removed");
    OpContext ctx;
    ctx.cancel = cancel;
    if (progress) ctx.on_progress = [&](const desmm::Progress& p) { progress("extract", p.done, p.total); };
    auto ex = archive->extract(fresh, "", ctx);
    if (!ex.ok()) {
        remove_all_quiet(fresh);
        if (ex.error().code == ErrorCode::Cancelled) return fail(Fail::Cancelled, "cancelled");
        return fail(ex.error().code == ErrorCode::IoError ? Fail::Space : Fail::Package, ex.error().message);
    }
    if (!is_x64_program(fresh / "desmm-ui.exe")) {
        remove_all_quiet(fresh);
        return fail(Fail::Package, "desmm-ui.exe in the package is not a 64-bit Windows program");
    }
    Journal j;
    j.state = "staged";
    j.from = opt.current_version;
    j.to = manifest.version;
    j.exe_name = opt.exe_name;
    for (std::string p : archive->file_paths()) {
        if (ascii_lower(p) == "desmm-ui.exe" && opt.exe_name != p) {
            fs::rename(fresh / p, fresh / path_from_utf8(opt.exe_name), ec);
            if (ec) return fail(Fail::Package, "the new program could not be renamed");
            p = opt.exe_name;
        }
        j.files.emplace_back(p, fs::exists(opt.program_dir / path_from_utf8(p), ec));
    }
    // the program last: while the others move, the .exe on disk is still the old one, which knows how to undo them
    std::stable_partition(j.files.begin(), j.files.end(), [&](const auto& f) { return f.first != opt.exe_name; });
    if (cancelled()) {
        remove_all_quiet(fresh);
        return fail(Fail::Cancelled, "cancelled");
    }
    if (!write_journal(opt.program_dir, j)) return fail(Fail::ReadOnly, "the journal could not be written");
    return {};
}

StageResult stage_update(IHttpClient& http, const Server& server, const ManagerRelease& release, const StageOptions& opt,
                         const StageProgress& progress, const std::atomic<bool>* cancel) {
    if (!folder_writable(opt.program_dir)) return fail(Fail::ReadOnly, "the program's folder cannot be written");
    const fs::path work = work_dir(opt.program_dir);
    ProcessLock lock;
    if (!lock.acquire(lock_path(opt.program_dir), 0)) return fail(Fail::Busy, "another update is running");
    if (free_bytes(opt) < release.manifest.size * 3 + kMargin) return fail(Fail::Space, "not enough free disk space to download");
    DownloadRequest rq;
    rq.url = release.url;
    rq.sha256 = release.manifest.sha256;
    rq.size = release.manifest.size;
    rq.label = release.manifest.file;
    DownloadOptions o;
    o.cache_dir = work / "download";
    o.url_policy.allow_loopback_http = !server.test_base.empty();
    o.retry_delay_ms = server.test_base.empty() ? 1000 : 0;
    OpContext ctx;
    ctx.cancel = cancel;
    if (progress)
        ctx.on_progress = [&](const desmm::Progress& p) {
            if (p.step == "download") progress("download", p.done, release.manifest.size);
        };
    GuardedHttp guarded(http, server);
    auto got = download_to_cache(guarded, rq, o, ctx);
    if (!got.ok()) {
        const auto code = got.error().code;
        const std::string why = got.error().message;
        remove_all_quiet(work / "download");
        if (code == ErrorCode::Cancelled) return fail(Fail::Cancelled, why);
        if (code == ErrorCode::HashMismatch) return fail(Fail::Damaged, why);
        if (code == ErrorCode::SizeMismatch) return fail(Fail::Size, why);
        if (code == ErrorCode::IoError) return fail(free_bytes(opt) < release.manifest.size * 2 ? Fail::Space : Fail::ReadOnly, why);
        return fail(Fail::Network, why);
    }
    return stage_package(got->path, release.manifest, opt, progress, cancel);
}

// --- the swap ---------------------------------------------------------------------------------------------------------

bool swap_in(const fs::path& program_dir, std::string* error, size_t fail_after) {
    auto said = [&](const std::string& s) {
        if (error) *error = s;
        return false;
    };
    auto j = read_journal(program_dir);
    if (!j || j->state != "staged") return said("nothing is staged");
    const fs::path work = work_dir(program_dir), fresh = work / "new", old = work / "old";
    std::error_code ec;
    if (!remove_all_quiet(old)) return said("an older backup could not be removed");
    for (auto& [rel, existed] : j->files) {
        const fs::path target = program_dir / path_from_utf8(rel);
        if (!fs::exists(fresh / path_from_utf8(rel), ec)) return said("a new file is missing: " + rel);
        existed = fs::exists(target, ec);
        if (!existed) continue;
        if (!can_replace(target)) return said("a file is in use or read only: " + rel);
        const fs::path keep = old / path_from_utf8(rel);
        fs::create_directories(keep.parent_path(), ec);
        fs::copy_file(target, keep, fs::copy_options::overwrite_existing, ec);
        if (ec || !flush_file_to_disk(keep)) return said("the old copy of " + rel + " could not be saved");
    }
    for (const auto& f : j->files) flush_file_to_disk(fresh / path_from_utf8(f.first));
    j->state = "swapping";   // from here on the backups are complete, so an interruption can be undone
    if (!write_journal(program_dir, *j)) return said("the journal could not be written");
    size_t done = 0;
    for (const auto& [rel, existed] : j->files) {
        if (done++ >= fail_after) return said("stopped on purpose");
        const fs::path target = program_dir / path_from_utf8(rel);
        fs::create_directories(target.parent_path(), ec);
        if (!replace_file(fresh / path_from_utf8(rel), target, old)) return said("could not replace " + rel);
    }
    j->state = "swapped";
    if (!write_journal(program_dir, *j)) return said("the journal could not be written");
    return true;
}

bool roll_back(const fs::path& program_dir, std::string* error) {
    auto j = read_journal(program_dir);
    if (!j) {
        if (error) *error = "no journal";
        return false;
    }
    const fs::path work = work_dir(program_dir), old = work / "old";
    std::error_code ec;
    bool ok = true;
    if (j->state == "swapping" || j->state == "swapped") {
        for (const auto& [rel, existed] : j->files) {
            const fs::path target = program_dir / path_from_utf8(rel);
            if (!existed) {
                fs::remove(target, ec);
                continue;
            }
            const fs::path keep = old / path_from_utf8(rel);
            if (same_content(keep, target)) continue;   // never moved (or the running program itself): nothing to do
            fs::path back = keep;   // a copy goes back, so the backup stays until everything is restored
            back += ".restore";
            fs::copy_file(keep, back, fs::copy_options::overwrite_existing, ec);
            if (ec || !flush_file_to_disk(back) || !replace_file(back, target, old)) {
                ok = false;
                if (error) *error = "could not restore " + rel;
            }
        }
    }
    if (!ok) return false;   // the journal stays, so the next start tries again
    j->state = "rolled_back";
    return write_journal(program_dir, *j);
}

int apply_update(const fs::path& program_dir, const ApplyHooks& hooks) {
    ProcessLock lock;
    if (!lock.acquire(lock_path(program_dir), 5000)) return 2;
    auto j = read_journal(program_dir);
    if (!j || j->state != "staged") return 2;
    if (hooks.wait_for_program && !hooks.wait_for_program()) return 2;
    const fs::path exe = program_dir / path_from_utf8(j->exe_name);
    std::vector<std::string> old_args = j->relaunch, new_args = j->relaunch;
    new_args.push_back("--after-update");
    old_args.push_back("--update-failed");
    std::error_code ec;
    fs::remove(started_path(program_dir), ec);
    std::string why;
    if (swap_in(program_dir, &why) && hooks.start_and_confirm && hooks.start_and_confirm(exe, new_args, started_path(program_dir))) {
        if (auto now = read_journal(program_dir)) {
            now->state = "done";
            write_journal(program_dir, *now);
        }
        return 0;
    }
    const bool back = roll_back(program_dir, &why);
    if (!back) (void)write_file_atomic(work_dir(program_dir) / "rollback-failed.txt", why);
    if (hooks.start) hooks.start(exe, old_args);
    return 1;
}

void mark_started(const fs::path& program_dir, const std::string& version) { (void)write_file_atomic(started_path(program_dir), version); }

bool clean_up(const fs::path& program_dir) {
    std::error_code ec;
    const fs::path work = work_dir(program_dir);
    if (!fs::exists(work, ec)) return true;
    {
        ProcessLock lock;
        if (!lock.acquire(lock_path(program_dir), 0)) return false;   // an update is using it
    }
    return remove_all_quiet(work);
}

Startup recover_on_start(const fs::path& program_dir, const std::string& running_version, bool after_update, bool update_failed) {
    std::error_code ec;
    if (!fs::exists(work_dir(program_dir), ec)) return update_failed ? Startup::Failed : Startup::Nothing;
    {
        ProcessLock lock;
        if (!lock.acquire(lock_path(program_dir), 0)) {
            if (after_update) return Startup::Nothing;   // the updater is waiting for us to start
            return update_failed ? Startup::Failed : Startup::Wait;
        }
    }
    auto j = read_journal(program_dir);
    if (!j || j->state == "staged" || j->state == "done" || j->state == "rolled_back") {
        clean_up(program_dir);
        return update_failed ? Startup::Failed : Startup::Nothing;
    }
    if (after_update && j->state == "swapped") return Startup::Nothing;
    if (running_version == j->to && j->from != j->to) {   // everything moved (the program goes last) and the new one is running
        j->state = "done";
        write_journal(program_dir, *j);
        clean_up(program_dir);
        return Startup::Updated;
    }
    if (!roll_back(program_dir)) return Startup::Recovered;
    clean_up(program_dir);
    return Startup::Recovered;
}

}  // namespace desmm::updates
