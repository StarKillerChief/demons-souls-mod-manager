// SPDX-License-Identifier: MIT
// The catalog side of the manager: catalog sources and loading, installing a catalog entry (a GitHub release, or a
// folder built on this PC from the player's own game), update checks, and collections.
#include <algorithm>
#include <cctype>
#include <cstring>
#include <functional>
#include <set>

#include "desmm/manager.hpp"
#include "desmm/merge.hpp"
#include "desmm/sha256.hpp"
#include "desmm/util.hpp"
#include "desmm/version.hpp"

namespace fs = std::filesystem;

namespace desmm {

namespace {

std::string github_address(const std::string& repo) { return "https://github.com/" + repo; }

// The file an installed Nexus mod should be at: what replaced its file (the author's update chain), else the newest main
// file when that one has a newer version number. nullptr when the installed file is not listed any more and nothing fits.
const NexusFile* nexus_latest_file(const NexusFileList& list, const ModMeta& meta) {
    const int64_t installed = meta.source.nexus_file_id;
    const NexusFile* cur = list.find(list.latest_of(installed));
    const NexusFile* best = nullptr;
    if (meta.source.extra.empty())
        for (const NexusFile& f : list.files)
            if (f.is_main() && (!best || (f.primary && !best->primary))) best = &f;
    if (cur && cur->file_id != installed) return cur;   // replaced by a newer upload
    if (best && best->file_id != installed && is_newer_version(best->version, meta.version)) return best;
    return cur;
}

std::string cut(const std::string& s, size_t n) {
    if (s.size() <= n) return s;
    std::string o = s.substr(0, n);
    while (!o.empty() && (static_cast<unsigned char>(o.back()) & 0xC0) == 0x80) o.pop_back();
    return o + "...";
}

Json sources_json(const std::vector<CatalogSourceCfg>& v) {
    Json root = Json::object_();
    Json arr = Json::array_();
    for (const auto& s : v) {
        Json j = Json::object_();
        j.set("url", s.url);
        j.set("enabled", s.enabled);
        arr.push(std::move(j));
    }
    root.set("sources", std::move(arr));
    return root;
}

}  // namespace

// ---------------------------------------------------------------------------------------------- sources and loading

IProcessRunner* Manager::runner_unlocked() {
    if (opt_.runner) return opt_.runner;
    if (!owned_runner_) owned_runner_ = make_default_process_runner();
    return owned_runner_.get();
}

Result<std::vector<CatalogSourceCfg>> Manager::sources_unlocked() {
    std::vector<CatalogSourceCfg> out;
    const fs::path file = loc_.manager_dir / "catalogs.json";
    std::error_code ec;
    if (!fs::exists(file, ec)) {
        for (const auto& u : opt_.default_catalog_urls) out.push_back({u, true});
        return out;
    }
    auto text = read_text_file(file, 1u << 20);
    auto j = text.ok() ? Json::parse(text.value()) : Result<Json>(text.error());
    if (!j.ok() || !j->is_object())
        return make_error(ErrorCode::StateCorrupt, "catalogs.json", "The list of catalogs (catalogs.json) could not be read.", "It was left untouched. Move it aside to start with an empty list.");
    if (const Json* a = j->get("sources"); a && a->is_array())
        for (const Json& e : a->array)
            if (e.is_object() && !e.str("url").empty()) out.push_back({e.str("url"), e.bool_or("enabled", true)});
    return out;
}

Result<std::vector<CatalogSourceCfg>> Manager::catalog_sources() {
    std::lock_guard<std::mutex> lock(mu_);
    return sources_unlocked();
}

Status Manager::set_catalog_sources(const std::vector<CatalogSourceCfg>& sources) {
    std::lock_guard<std::mutex> lock(mu_);
    if (sources.size() > 20) return make_error(ErrorCode::InvalidArgument, "catalogs", "That is too many catalogs (the limit is 20).", "Remove some.");
    std::vector<CatalogSourceCfg> clean;
    std::set<std::string> seen;
    for (CatalogSourceCfg s : sources) {
        while (!s.url.empty() && std::isspace((unsigned char)s.url.back())) s.url.pop_back();
        while (!s.url.empty() && std::isspace((unsigned char)s.url.front())) s.url.erase(s.url.begin());
        if (s.url.empty()) continue;
        if (s.url.find("://") != std::string::npos) {
            if (auto st = validate_url(s.url, opt_.url_policy); !st.ok())
                return make_error(ErrorCode::InsecureUrl, s.url, "\"" + s.url + "\" cannot be used as a catalog address: catalogs must be https links, or a file on this PC.", "Use an https:// address.");
        } else if (!is_valid_utf8(s.url) || s.url.size() > 400) {
            return make_error(ErrorCode::InvalidArgument, s.url, "That catalog address is not usable.", "");
        }
        if (seen.insert(s.url).second) clean.push_back(s);
    }
    std::error_code ec;
    fs::create_directories(loc_.manager_dir, ec);
    return write_file_atomic(loc_.manager_dir / "catalogs.json", sources_json(clean).dump(2) + "\n");
}

CatalogLoadOptions Manager::catalog_options_unlocked(bool network) {
    CatalogLoadOptions o;
    o.network = network;
    o.http = network ? http() : nullptr;
    o.builtin = opt_.builtin_catalog;
    o.official = opt_.official_catalog;
    if (auto s = sources_unlocked(); s.ok()) o.sources = s.value();
    o.cache_dir = loc_.manager_dir / "cache" / "catalog";
    o.url_policy = opt_.url_policy;
    o.app_version = opt_.app_version;
    return o;
}

Result<CatalogData> Manager::catalog_refresh(bool network, const OpContext& ctx) {
    CatalogLoadOptions o;
    {
        std::lock_guard<std::mutex> lock(mu_);
        o = catalog_options_unlocked(network);
    }
    CatalogData d = load_catalogs(o, ctx);   // the network is used without holding the manager's lock
    std::lock_guard<std::mutex> lock(mu_);
    catalog_ = std::make_shared<const CatalogData>(d);
    return d;
}

CatalogData Manager::catalog_loaded() {
    std::lock_guard<std::mutex> lock(mu_);
    if (!catalog_) catalog_ = std::make_shared<const CatalogData>(load_catalogs(catalog_options_unlocked(false)));
    return *catalog_;
}

// ----------------------------------------------------------------------------------------------- installing an entry

namespace {
/// The file an author's page offers first: the one marked primary, else the first main file (many pages mark none). 0 = no main file.
template <class Files>
int64_t main_nexus_file(const Files& list) {
    int64_t first = 0;
    for (const NexusFile& f : list.files) {
        if (!f.is_main()) continue;
        if (f.primary) return f.file_id;
        if (!first) first = f.file_id;
    }
    return first;
}
}  // namespace

struct Manager::EntryInstall {
    const CatalogEntry* entry = nullptr;
    std::string variant_id;        // the main variant ("" = none)
    std::string extra_id;          // set when this install is an optional extra
    std::map<std::string, std::string> options;
    std::string tag;
    std::optional<int> archive_variant;
    bool enable = true, replace = false, allow_unverified = false;
    std::string name;              // the folder
    std::string asset;             // exact name or pattern; "" = the release's only .zip
};

Result<InstallOutcome> Manager::install_entry_unlocked(const EntryInstall& what, const OpContext& ctx, double lo, double hi, std::vector<std::string>* notes) {
    const CatalogEntry& e = *what.entry;
    if (e.soon || e.source.kind == "none")
        return make_error(ErrorCode::NothingToInstall, e.id, "\"" + e.name + "\" can't be installed from here: the author only has a page for it.", "Open the author's page.", {e.homepage});
    if (e.source.kind == "nexus") {
        if (e.source.mod_id <= 0) return make_error(ErrorCode::NothingToInstall, e.id, "\"" + e.name + "\" has no Nexus page number in the catalog.", "Open the author's page.", {e.homepage});
        if (!nexus_unlocked()->available())
            return make_error(ErrorCode::NexusSignInRequired, "nexus", "Sign in to Nexus first.", "Open \"Sign in to Nexus\" and enter your personal key.", {e.homepage});
        NexusInstallRequest nr;
        nr.mod_id = e.source.mod_id;
        nr.mod_name = e.name;
        nr.enable = what.enable;
        nr.replace = what.replace;
        nr.archive_variant = what.archive_variant;
        NexusFilePick pick;
        pick.folder = what.name;
        pick.extra = !what.extra_id.empty();
        const std::string vid = pick.extra ? what.extra_id : what.variant_id;
        for (const auto& v : e.variants)
            if (!vid.empty() && v.id == vid) pick.file_id = v.file_id;
        if (pick.file_id <= 0 && !e.source.file_ids.empty()) pick.file_id = e.source.file_ids.front();
        if (pick.file_id <= 0) {
            auto fl = nexus_unlocked()->files(e.source.mod_id);
            if (!fl.ok()) return fl.error();   // no internet, a key Nexus refused...: say that, not "no file"
            pick.file_id = main_nexus_file(fl.value());
        }
        if (pick.file_id <= 0) return make_error(ErrorCode::NothingToInstall, e.id, "The Nexus page of \"" + e.name + "\" has no main file to install.", "Open the mod's page.", {e.homepage});
        nr.files.push_back(pick);
        auto r = install_nexus_unlocked(nr, ctx, lo, hi);
        if (!r.ok()) return r.error();
        if (r->status == CatalogInstallOutcome::Status::NeedsVariant) {
            InstallOutcome o;
            o.status = InstallOutcome::Status::NeedsVariant;
            o.analysis = r->needs_variant;
            return o;
        }
        return r->installed.front();
    }
    if (e.source.kind == "generated") {
        auto g = install_generated_unlocked(what, ctx, lo, hi);
        if (g.ok() && notes)
            for (const auto& w : g->warnings) notes->push_back(w);
        return g;
    }

    GithubInstallRequest g;
    g.repo = e.source.repo;
    g.asset = what.asset;
    g.tag = what.tag;
    g.name = what.name;
    g.variant = what.archive_variant;
    g.enable = what.enable;
    g.replace = what.replace;
    g.allow_unverified = what.allow_unverified;
    g.catalog_id = e.id;
    g.variant_id = what.extra_id.empty() ? what.variant_id : std::string();
    g.extra_id = what.extra_id;
    g.asset_pattern = what.asset.find_first_of("*?") != std::string::npos ? what.asset : std::string();
    g.certified = e.certified;
    g.sha256 = e.locked_sha256(g.variant_id, g.extra_id);
    if (!g.sha256.empty()) {   // the approved version and no other, whatever was asked for
        if (notes && !what.tag.empty() && what.tag != e.source.tag) notes->push_back("\"" + e.name + "\" was installed in the version we checked (" + e.source.tag + "), not in " + what.tag + ".");
        g.tag = e.source.tag;
        return install_github_unlocked(g, ctx, lo, hi);
    }
    auto r = install_github_unlocked(g, ctx, lo, hi);
    if (!r.ok() && r.error().code == ErrorCode::ReleaseNotFound && !what.tag.empty()) {
        if (notes) notes->push_back("The version " + what.tag + " of \"" + e.name + "\" is not on GitHub any more, so the latest one was installed.");
        g.tag.clear();
        r = install_github_unlocked(g, ctx, lo, hi);
    }
    return r;
}

namespace {

// A line the build tool prints to warn the player ("AVISO: ..." or "ATENCAO: ..."): the text after the label, else empty.
std::string tool_warning(const std::string& line) {
    size_t i = 0;
    while (i < line.size() && (line[i] == ' ' || line[i] == '\t' || line[i] == '[' || line[i] == '!' || line[i] == '*' || line[i] == '#')) ++i;
    const std::string rest = line.substr(i);
    for (const char* label : {"AVISO", "ATENCAO", "ATEN\xC3\x87\xC3\x83O", "ATEN\xC3\x87" "AO"}) {
        const size_t n = std::strlen(label);
        if (rest.size() < n || ascii_lower(rest.substr(0, n)) != ascii_lower(std::string(label))) continue;
        size_t k = n;
        if (k < rest.size() && rest[k] == ']') ++k;
        if (k < rest.size() && rest[k] != ':' && rest[k] != ' ' && rest[k] != '-') continue;   // a word that only starts with it
        while (k < rest.size() && (rest[k] == ':' || rest[k] == ' ' || rest[k] == '-')) ++k;
        std::string t = rest.substr(k);
        while (!t.empty() && (t.back() == ' ' || t.back() == '\r' || t.back() == '\n')) t.pop_back();
        return t.empty() ? std::string("The build tool printed a warning.") : t;
    }
    return {};
}

// The helper's "@@{json}" progress lines to a fraction of its work.
double tool_fraction(const std::string& line, double previous) {
    if (line.compare(0, 2, "@@") != 0) return previous;
    auto j = Json::parse(line.substr(2), 4096);
    if (!j.ok() || !j->is_object()) return previous;
    const std::string step = j->str("step");
    double f = previous;
    if (step == "fonts") f = 0.05;
    else if (step == "text") f = 0.35;
    else if (step == "banners") f = 0.5;
    else if (step == "loading") {
        const double n = double(j->int_or("n")), total = std::max<double>(1, double(j->int_or("total", 17)));
        f = 0.5 + 0.4 * std::min(1.0, n / total);
    } else if (step == "writing") f = 0.93;
    return std::max(previous, f);
}

fs::path find_file_below(const fs::path& root, const std::string& name, int depth) {
    std::error_code ec;
    if (depth < 0) return {};
    for (auto it = fs::directory_iterator(root, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        if (it->is_regular_file(ec) && path_to_utf8(it->path().filename()) == name) return it->path();
    }
    ec.clear();
    for (auto it = fs::directory_iterator(root, ec); !ec && it != fs::directory_iterator(); it.increment(ec))
        if (it->is_directory(ec)) {
            fs::path p = find_file_below(it->path(), name, depth - 1);
            if (!p.empty()) return p;
        }
    return {};
}

}  // namespace

Result<InstallOutcome> Manager::install_generated_unlocked(const EntryInstall& what, const OpContext& ctx_in, double lo, double hi) {
    const CatalogEntry& e = *what.entry;
    const OpContext ctx = slice(ctx_in, lo, hi);
    const GeneratorDef* gen = find_generator(e.source.generator);
    if (!gen) return make_error(ErrorCode::NeedsNewerManager, e.id, "\"" + e.name + "\" needs a way of building its files that this version does not have.", "Update the manager.");
    if (ascii_lower(e.source.repo) != ascii_lower(gen->repo)) return make_error(ErrorCode::Unsupported, e.id, "That build may only come from " + gen->repo + ".", "");
    const fs::path usr = loc_.game_usrdir;
    std::error_code ec;
    if (usr.empty() || !fs::is_directory(usr, ec))
        return make_error(ErrorCode::GameFilesMissing, e.id, "\"" + e.name + "\" is built from your own copy of the game, and the manager does not know where it is yet.",
                          "Open Soulbrandt once and finish its setup (it asks for the game folder), then try again.");
    IHttpClient* client = http();
    IReleaseResolver* resolver = resolver_unlocked();
    if (!client || !resolver) return make_error(ErrorCode::NetworkError, e.id, "This build has no way to reach the internet.", "");

    // the choices the player made, limited to what the generator offers
    std::map<std::string, std::string> opts;
    for (const GeneratorOption& o : gen->options) {
        std::string v = o.default_choice;
        if (auto it = what.options.find(o.id); it != what.options.end() && std::find(o.choices.begin(), o.choices.end(), it->second) != o.choices.end()) v = it->second;
        opts[o.id] = v;
    }

    ctx.report_step("resolve", 0, 3, 0, 1, gen->repo);
    auto rel = what.tag.empty() ? resolver->latest(gen->repo) : resolver->by_tag(gen->repo, what.tag);
    if (!rel.ok() && rel.error().code == ErrorCode::ReleaseNotFound && !what.tag.empty()) rel = resolver->latest(gen->repo);
    if (!rel.ok()) return rel.error();
    auto asset = pick_asset(rel.value(), e.source.asset);
    if (!asset.ok()) return asset.error();

    // What is downloaded here is run, so there is no "install it anyway": without GitHub's checksum nothing happens.
    if (asset->sha256.empty())
        return make_error(ErrorCode::GeneratorFailed, e.id, "GitHub gives no checksum for \"" + asset->name + "\", and a file that is going to be run is not accepted without one.",
                          "Try again later, or report this to whoever made the listing.");
    DownloadRequest dr;
    dr.url = asset->url;
    dr.sha256 = asset->sha256;
    dr.size = asset->size;
    dr.label = asset->name;
    auto dl = download_to_cache(*client, dr, download_options_unlocked(), slice(ctx, 3, 35), 0, 100);
    if (!dl.ok()) return dl.error();

    // The pack is unpacked afresh from the verified download every time: what an earlier run left is not trusted.
    const fs::path pack = loc_.manager_dir / "generated" / gen->id / dl->sha256.substr(0, 16);
    {
        remove_all_quiet(pack);
        if (fs::exists(pack, ec))
            return make_error(ErrorCode::IoError, e.id, "The files of an earlier build are in use and could not be removed.", "Close whatever is using them and try again.");
        auto zip = ZipArchive::open(dl->path, opt_.zip_limits);
        if (!zip.ok()) return zip.error();
        auto ex = zip->extract(pack, "", slice(ctx, 35, 41), 0, 100);
        if (!ex.ok()) {
            remove_all_quiet(pack);
            return ex.error();
        }
    }
    // its program is about to run: what came is examined first, and not only the mod it makes
    if (auto safe = check_mod_files(pack, virus_scan(), slice(ctx, 41, 45)); !safe.ok()) {
        remove_all_quiet(pack);
        if (safe.error().code == ErrorCode::ModUnsafe) remove_all_quiet(dl->path);
        return safe.error();
    }
    const fs::path script = find_file_below(pack, "install_ptbr.py", 4);
    const fs::path python = script.empty() ? fs::path() : script.parent_path().parent_path().parent_path() / "python" / "python.exe";
    if (script.empty() || !fs::is_regular_file(python, ec)) {
        remove_all_quiet(pack);   // unpack again next time
        return make_error(ErrorCode::GeneratorFailed, e.id, "The downloaded translation pack does not have the files the manager expects.", "Try again; if it keeps failing, use Report a problem.");
    }

    // build the mod folder next to the others being installed (same volume as the mods folder)
    const fs::path out = staging_dir() / path_from_utf8("gen-" + e.id + "-" + std::to_string(now()));
    fs::create_directories(staging_dir(), ec);
    remove_all_quiet(out);
    remove_all_quiet(fs::path(out.string() + ".new"));
    IProcessRunner* runner = runner_unlocked();
    if (!runner) return make_error(ErrorCode::Unsupported, e.id, "This build cannot build the translation on this system.", "");
    // --program lets the tool install what lives next to Soulbrandt's program (the movie subtitles); older tools do not know it
    const bool with_program = loc_.program_found && !loc_.program_dir.empty() && fs::is_directory(loc_.program_dir, ec);
    std::vector<std::string> warnings;
    auto run_tool = [&](bool pass_program, bool* flag_unknown) -> Result<ProcessResult> {
        ProcessSpec spec;
        spec.exe = python;
        spec.cwd = script.parent_path();
        spec.args = {"-I", "-X", "utf8", path_to_utf8(script), "install", "--game", path_to_utf8(usr), "--mod-out", path_to_utf8(out), "--fonts", opts["fonts"]};
        if (pass_program) {
            spec.args.push_back("--program");
            spec.args.push_back(path_to_utf8(loc_.program_dir));
        }
        spec.env = {{"PTBR_PROGRESS", "1"}, {"PYTHONIOENCODING", "utf-8"}, {"DES_MODS_DIR", path_to_utf8(loc_.mods_dir)}};
        double frac = 0;
        warnings.clear();
        ctx.report_step("generate", 45, 45, 0, 1, e.name);
        return runner->run(
            spec,
            [&](const std::string& line) {
                frac = tool_fraction(line, frac);
                ctx.report_step("generate", 45, 90, uint64_t(frac * 1000), 1000, e.name);
                if (auto w = tool_warning(line); !w.empty() && std::find(warnings.begin(), warnings.end(), w) == warnings.end()) warnings.push_back(w);
                if (flag_unknown && line.find("unrecognized arguments") != std::string::npos) *flag_unknown = true;
            },
            ctx.cancel);
    };
    auto cleanup = [&] {
        remove_all_quiet(out);
        remove_all_quiet(fs::path(out.string() + ".new"));
    };
    bool unknown_flag = false;
    auto run = run_tool(with_program, &unknown_flag);
    if (run.ok() && run->exit_code != 0 && with_program && unknown_flag) {   // an older tool: build without it
        cleanup();
        run = run_tool(false, nullptr);
    }
    if (!run.ok()) {
        cleanup();
        return run.error();
    }
    if (run->exit_code != 0 || !fs::is_directory(out, ec)) {
        cleanup();
        std::vector<std::string> tail = run->tail;
        if (tail.size() > 3) tail.erase(tail.begin(), tail.end() - 3);
        return make_error(ErrorCode::GeneratorFailed, e.id, "\"" + e.name + "\" could not be built from your game files. Your game was not changed.",
                          "Check that the game folder Soulbrandt uses is your original copy, then try again.", tail);
    }

    InstallRequest ir;
    ir.staged_folder = out;
    ir.name = what.name;
    ir.enable = what.enable;
    ir.replace = what.replace;
    ir.source.kind = "generated";
    ir.source.repo = gen->repo;
    ir.source.tag = rel->tag;
    ir.source.asset = asset->name;
    ir.source.url = asset->url;
    ir.source.catalog = e.id;
    ir.source.variant_id = what.variant_id;
    ir.source.asset_pattern = e.source.asset;
    ir.source.options = format_options(opts);
    ir.version = rel->tag;
    auto r = install_unlocked(ir, ctx, 90, 100);
    if (!r.ok()) cleanup();
    else r->warnings = warnings;
    return r;
}

bool Manager::complete_movie_subtitles(const OpContext& ctx) {
    std::lock_guard<std::mutex> lock(mu_);
    std::error_code ec;
    const fs::path dll = loc_.program_dir / "avcodec-62.dll";
    if (!loc_.program_found || !fs::is_regular_file(loc_.program_dir / "Soulbrandt.exe", ec) || !fs::is_regular_file(dll, ec)) return false;
    const auto mod = std::find_if(state_.mods.begin(), state_.mods.end(), [](const auto& m) { return m.second.source.kind == "generated" && m.second.source.catalog == "ptbr"; });
    if (mod == state_.mods.end() || !fs::is_directory(loc_.mods_dir / path_from_utf8(mod->first), ec)) return false;
    // the newest pack that built the translation here
    const fs::path root = loc_.manager_dir / "generated" / "ptbr";
    fs::path script;
    fs::file_time_type best{};
    for (auto it = fs::directory_iterator(root, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code e;
        const auto t = fs::last_write_time(it->path(), e);
        if (e || !it->is_directory(e)) continue;
        if (const fs::path s = find_file_below(it->path(), "ptbr_soulbrandt.py", 4); !s.empty() && (script.empty() || t > best)) script = s, best = t;
    }
    if (script.empty()) return false;
    const auto ours = read_text_file(script.parent_path() / "movie_subs" / "avcodec-62.dll");
    const fs::path python = script.parent_path().parent_path().parent_path() / "python" / "python.exe";
    if (!ours.ok() || !fs::is_regular_file(python, ec)) return false;
    const uint64_t size = fs::file_size(dll, ec);
    if (size == ours->size() && fs::exists(loc_.program_dir / "movie_subs" / "ptbr-mod.txt", ec))
        if (const auto there = read_text_file(dll); there.ok() && there.value() == ours.value()) return false;   // in place
    const std::string state = path_to_utf8(script.parent_path().parent_path().parent_path().filename()) + "|" + path_to_utf8(loc_.program_dir) + "|" + std::to_string(size) + "|" +
                              std::to_string(fs::last_write_time(dll, ec).time_since_epoch().count());
    const fs::path note = root / "subtitles-tried.txt";
    if (const auto tried = read_text_file(note, 1u << 16); tried.ok() && tried.value() == state) return false;
    IProcessRunner* runner = runner_unlocked();
    if (!runner || running_unlocked()) return false;
    write_file_atomic(note, state);
    ProcessSpec spec;
    spec.exe = python;
    spec.cwd = script.parent_path();
    spec.args = {"-I", "-X", "utf8", path_to_utf8(script), "legendas", "--program", path_to_utf8(loc_.program_dir)};
    spec.env = {{"PYTHONIOENCODING", "utf-8"}, {"DES_MODS_DIR", path_to_utf8(loc_.mods_dir)}};
    const auto run = runner->run(spec, [](const std::string&) {}, ctx.cancel);
    return run.ok() && run->exit_code == 0;
}

// ------------------------------------------------------------------------------------------- installing from the catalog

namespace {

struct Step {
    const CatalogEntry* entry = nullptr;
    std::string extra;   // the extra's id when this step is an optional extra
    bool dependency = false;
};

}  // namespace

Result<CatalogInstallOutcome> Manager::install_catalog(const CatalogInstallRequest& rq, const OpContext& ctx) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    return install_catalog_unlocked(rq, ctx, 0, 100);
}

Result<CatalogInstallOutcome> Manager::install_catalog_unlocked(const CatalogInstallRequest& rq, const OpContext& ctx_in, double lo, double hi) {
    const OpContext ctx = slice(ctx_in, lo, hi);
    if (!catalog_) catalog_ = std::make_shared<const CatalogData>(load_catalogs(catalog_options_unlocked(false)));
    const CatalogData& cat = *catalog_;
    const CatalogEntry* entry = cat.find(rq.id);
    if (!entry) return make_error(ErrorCode::NotFound, rq.id, "That mod is not in the catalog (any more).", "Refresh the catalog and try again.");

    auto installed_as = [&](const std::string& id, const std::string& extra) -> std::string {
        for (const auto& [name, meta] : state_.mods)
            if (meta.source.catalog == id && meta.source.extra == extra && fs::is_directory(loc_.mods_dir / path_from_utf8(name))) return name;
        return {};
    };

    // the plan: what it needs (deepest first), the entry, then the extras
    std::vector<Step> steps;
    CatalogInstallOutcome out;
    std::set<std::string> visiting, done;
    std::function<Status(const CatalogEntry&)> visit = [&](const CatalogEntry& e) -> Status {
        if (visiting.size() > 32) return make_error(ErrorCode::InvalidArgument, e.id, "This mod needs too many others, one inside the other.", "Tell the owner of the catalog.");
        if (!visiting.insert(e.id).second) return make_error(ErrorCode::InvalidArgument, e.id, "\"" + e.name + "\" needs itself (a loop in the catalog).", "");
        for (const std::string& req : e.requires_) {
            if (done.count(req)) continue;
            const CatalogEntry* r = cat.find(req);
            if (!r) return make_error(ErrorCode::NotFound, req, "\"" + e.name + "\" needs another mod (\"" + req + "\") that is not in the catalog.", "Install that mod by hand, or ask the author.");
            if (const std::string have = installed_as(req, ""); !have.empty()) {
                out.skipped.push_back(have);
                done.insert(req);
                continue;
            }
            if (auto st = visit(*r); !st.ok()) return st;
            steps.push_back({r, "", true});
            done.insert(req);
        }
        visiting.erase(e.id);
        return ok_status();
    };
    if (rq.with_requirements)
        if (auto st = visit(*entry); !st.ok()) return st.error();
    steps.push_back({entry, "", false});
    for (const std::string& x : rq.extras) {
        bool ok = false;
        for (const auto& v : entry->variants)
            if (v.optional && v.id == x) ok = true;
        if (!ok) return make_error(ErrorCode::VariantInvalid, x, "\"" + entry->name + "\" has no optional extra called \"" + x + "\".", "Pick one from the list.");
        steps.push_back({entry, x, false});
    }

    // refuse before downloading anything when a folder is in the way (a needed mod that is there already is fine)
    {
        std::vector<Step> kept;
        for (const Step& s : steps) {
            const std::string name = s.extra.empty() ? s.entry->folder_name() : s.entry->folder_name() + " - " + [&] {
                for (const auto& v : s.entry->variants)
                    if (v.id == s.extra) return v.label.get("en");
                return s.extra;
            }();
            bool exists = false;
            for (const std::string& n : subfolder_names(loc_.mods_dir))
                if (ascii_lower(n) == ascii_lower(name)) exists = true;
            if (exists && s.dependency) {
                out.skipped.push_back(name);
                continue;
            }
            if (exists && !rq.replace)
                return make_error(ErrorCode::AlreadyExists, name, "A mod named \"" + name + "\" is already installed.", "Update it instead.", {name});
            kept.push_back(s);
        }
        steps = std::move(kept);
    }

    const size_t n = steps.size();
    for (size_t i = 0; i < n; ++i) {
        if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, entry->id, "Cancelled.", "");
        const Step& s = steps[i];
        const CatalogEntry& e = *s.entry;
        EntryInstall w;
        w.entry = &e;
        w.tag = s.dependency ? std::string() : rq.tag;
        w.enable = rq.enable;
        w.replace = rq.replace && !s.dependency;
        w.allow_unverified = rq.allow_unverified;
        w.archive_variant = s.dependency ? std::nullopt : rq.archive_variant;
        w.options = rq.options;
        if (s.extra.empty()) {
            w.name = e.folder_name();
            std::string vid = s.dependency ? std::string() : rq.variant;
            if (e.main_variants() > 0) {
                const CatalogVariant* pick = nullptr;
                for (const auto& v : e.variants)
                    if (!v.optional && ((!vid.empty() && v.id == vid) || (vid.empty() && v.recommended && !pick))) pick = &v;
                if (!pick && vid.empty())
                    for (const auto& v : e.variants)
                        if (!v.optional && !pick) pick = &v;
                if (!pick) return make_error(ErrorCode::VariantInvalid, vid, "\"" + e.name + "\" has no version called \"" + vid + "\".", "Pick one from the list.");
                w.variant_id = pick->id;
                w.asset = pick->asset;
            }
            if (w.asset.empty()) w.asset = e.source.asset;
        } else {
            const CatalogVariant* x = nullptr;
            for (const auto& v : e.variants)
                if (v.id == s.extra) x = &v;
            w.extra_id = s.extra;
            w.name = e.folder_name() + " - " + x->label.get("en");
            w.asset = x->asset.empty() ? e.source.asset : x->asset;
        }
        const double a = 100.0 * double(i) / double(n), b = 100.0 * double(i + 1) / double(n);
        auto r = install_entry_unlocked(w, ctx, a, b, &out.notes);
        if (!r.ok()) return r.error();
        if (r->status == InstallOutcome::Status::NeedsVariant) {
            out.status = CatalogInstallOutcome::Status::NeedsVariant;
            out.needs_variant = r->analysis;
            if (n == 1) out.resume = r->resume;
            return out;
        }
        out.names.push_back(r->name);
        out.installed.push_back(r.value());
    }

    // an extra goes just above its mod: it adds to what the mod does
    if (!rq.extras.empty() && !out.names.empty()) {
        const std::string main_name = out.names[out.names.size() - 1 - rq.extras.size()];
        auto ov = order_unlocked();
        if (ov.ok()) {
            auto next = ov->effective;
            for (size_t k = out.names.size() - rq.extras.size(); k < out.names.size(); ++k) {
                size_t at = 0;
                for (size_t j = 0; j < next.size(); ++j)
                    if (next[j].name == main_name) at = j;
                if (auto mv = order_move(next, out.names[k], MoveSpec{MoveSpec::Kind::ToIndex, at}); mv.ok()) next = mv.value();
            }
            (void)commit_order(next);
        }
    }
    ctx.report_step("finish", 100, 100, 1, 1, entry->name);
    return out;
}

// ------------------------------------------------------------------------------------------------------------ updates

namespace {
/// What the lists say about the next version of an installed GitHub mod.
struct NextVersion {
    const CatalogEntry* entry = nullptr;   // the entry that locks it to an approved file (sha256)
    std::string sha256;
    bool ours = false;                     // only our own list may say what comes next
    bool refused = false;                  // our list controls it and does not approve anything: no update at all
};

NextVersion next_version(const CatalogData& lists, const ModSource& src) {
    NextVersion n;
    const std::string owner = ascii_lower(src.repo.substr(0, src.repo.find('/')));
    const bool trusted = std::any_of(lists.authors.begin(), lists.authors.end(), [&](const std::string& who) { return ascii_lower(who) == owner; });
    n.ours = src.certified || trusted;   // version 0.1.0 did not write the mark; what it could install from our list is from these accounts
    const CatalogEntry* e = src.kind == "github" && !src.catalog.empty() ? lists.find(src.catalog) : nullptr;
    // another project, or a list the player added answering for a mod of ours, says nothing
    if (e && (ascii_lower(e->source.repo) != ascii_lower(src.repo) || (n.ours && !e->certified))) e = nullptr;
    if (e) n.sha256 = e->locked_sha256(src.variant_id, src.extra);
    if (!n.sha256.empty()) {
        n.entry = e;
        return n;
    }
    if (!src.locked.empty()) n.refused = true;
    else if (src.certified) n.refused = !trusted;   // it follows its author's releases only while we trust the account
    return n;
}
}  // namespace

Result<std::vector<UpdateInfo>> Manager::check_updates(const OpContext& ctx, bool include_nexus) {
    struct Cand {
        std::string name;
        ModMeta meta;
    };
    std::vector<Cand> cands, nexus_cands;
    IReleaseResolver* resolver = nullptr;
    std::shared_ptr<const CatalogData> listed;
    {
        std::lock_guard<std::mutex> lock(mu_);
        refresh_state_unlocked();
        std::error_code ec;
        for (const auto& [name, meta] : state_.mods) {
            if ((meta.source.kind == "github" || meta.source.kind == "generated") && !meta.source.repo.empty() && fs::is_directory(loc_.mods_dir / path_from_utf8(name), ec)) cands.push_back({name, meta});
            if (include_nexus && meta.source.kind == "nexus" && meta.source.nexus_mod_id > 0 && fs::is_directory(loc_.mods_dir / path_from_utf8(name), ec)) nexus_cands.push_back({name, meta});
        }
        resolver = resolver_unlocked();
    }
    std::vector<UpdateInfo> out;
    if (cands.empty() && nexus_cands.empty()) return out;
    // the next approved version of a locked mod is in our list: it is read again for them
    if (std::any_of(cands.begin(), cands.end(), [](const Cand& c) { return !c.meta.source.locked.empty() || (c.meta.source.certified && c.meta.source.kind == "github"); })) (void)catalog_refresh(true, ctx);
    {
        std::lock_guard<std::mutex> lock(mu_);
        if (!catalog_) catalog_ = std::make_shared<const CatalogData>(load_catalogs(catalog_options_unlocked(false)));
        listed = catalog_;
    }
    std::map<std::string, Result<ReleaseInfo>> releases;
    size_t done = 0;
    for (const Cand& c : cands) {
        if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, "updates", "Cancelled.", "");
        ctx.report_step("resolve", 0, 100, done++, cands.size(), c.name);
        UpdateInfo u;
        u.name = c.name;
        u.source_kind = c.meta.source.kind;
        u.repo = c.meta.source.repo;
        u.installed_version = c.meta.version;
        // locked to an approved version: the list says what comes next, not the author's page
        const NextVersion next = c.meta.source.kind == "github" ? next_version(*listed, c.meta.source) : NextVersion{};
        if (const CatalogEntry* e = next.entry; e || next.refused) {
            if (!e) {
                u.error = "This mod is not on the list of checked mods any more.";
            } else {
                u.latest_version = e->source.tag;
                u.release_url = github_address(e->source.repo) + "/releases/tag/" + e->source.tag;
                bool comparable = false;
                compare_versions(e->source.tag, c.meta.version, &comparable);
                u.update_available = comparable ? is_newer_version(e->source.tag, c.meta.version) : e->source.tag != c.meta.version;
                if (u.update_available && !c.meta.ignored_update_version.empty() && c.meta.ignored_update_version == e->source.tag) {
                    u.update_available = false;
                    u.ignored = true;
                }
            }
            out.push_back(std::move(u));
            continue;
        }
        if (!resolver) {
            u.error = "This build has no way to reach the internet.";
            out.push_back(std::move(u));
            continue;
        }
        auto it = releases.find(c.meta.source.repo);
        if (it == releases.end()) it = releases.emplace(c.meta.source.repo, resolver->latest(c.meta.source.repo)).first;
        const auto& rel = it->second;
        if (!rel.ok()) {
            u.error = rel.error().message;
            out.push_back(std::move(u));
            continue;
        }
        u.latest_version = rel->tag;
        u.release_url = github_address(rel->repo) + "/releases/tag/" + rel->tag;
        u.notes = cut(rel->body, 1500);
        bool comparable = false;
        compare_versions(rel->tag, c.meta.version, &comparable);
        if (!comparable) {
            u.error = c.meta.version.empty() ? "The installed version is not known, so it cannot be compared." : "The version \"" + c.meta.version + "\" cannot be compared with \"" + rel->tag + "\".";
            out.push_back(std::move(u));
            continue;
        }
        u.update_available = is_newer_version(rel->tag, c.meta.version);
        if (u.update_available && !c.meta.ignored_update_version.empty() && c.meta.ignored_update_version == rel->tag) {
            u.update_available = false;
            u.ignored = true;
        }
        if (u.update_available) {
            const std::string want = !c.meta.source.asset_pattern.empty() ? c.meta.source.asset_pattern : c.meta.source.asset;
            auto a = pick_asset(rel.value(), want);
            if (!a.ok() && !want.empty() && c.meta.source.asset_pattern.empty()) a = pick_asset(rel.value(), "");   // renamed per version
            if (a.ok()) u.digest_missing = a->sha256.empty();
        }
        out.push_back(std::move(u));
    }
    if (!nexus_cands.empty()) {
        INexusSource* nx = nullptr;
        {
            std::lock_guard<std::mutex> lock(mu_);
            nx = nexus_unlocked();
        }
        std::map<int64_t, Result<NexusFileList>> lists;
        size_t ndone = 0;
        for (const Cand& c : nexus_cands) {
            if (ctx.cancelled()) return make_error(ErrorCode::Cancelled, "updates", "Cancelled.", "");
            ctx.report_step("resolve", 0, 100, ndone++, nexus_cands.size(), c.name);
            UpdateInfo u;
            u.name = c.name;
            u.source_kind = "nexus";
            u.installed_version = c.meta.version;
            u.nexus_mod_id = c.meta.source.nexus_mod_id;
            u.release_url = nexus_mod_page(u.nexus_mod_id);
            if (!nx->available()) {
                u.error = "Sign in to Nexus to check this mod.";
                out.push_back(std::move(u));
                continue;
            }
            auto it = lists.find(u.nexus_mod_id);
            if (it == lists.end()) it = lists.emplace(u.nexus_mod_id, nx->files(u.nexus_mod_id)).first;
            if (!it->second.ok()) {
                u.error = it->second.error().message;
                out.push_back(std::move(u));
                continue;
            }
            const NexusFile* latest = nexus_latest_file(it->second.value(), c.meta);
            if (!latest) {
                u.error = "The file is no longer listed on the mod's page.";
                out.push_back(std::move(u));
                continue;
            }
            u.latest_version = latest->version;
            u.nexus_file_id = latest->file_id;
            u.release_url = nexus_mod_page(u.nexus_mod_id, latest->file_id);
            u.update_available = latest->file_id != c.meta.source.nexus_file_id;
            if (u.update_available && !c.meta.ignored_update_version.empty() && c.meta.ignored_update_version == latest->version) {
                u.update_available = false;
                u.ignored = true;
            }
            out.push_back(std::move(u));
        }
    }
    return out;
}

Result<NexusInstallRequest> Manager::nexus_update_request_unlocked(const std::string& name) {
    auto it = state_.mods.find(name);
    if (it == state_.mods.end() || it->second.source.kind != "nexus" || it->second.source.nexus_mod_id <= 0)
        return make_error(ErrorCode::Unsupported, name, "\"" + name + "\" was not installed from Nexus.", "");
    const ModMeta meta = it->second;
    INexusSource* nx = nexus_unlocked();
    if (!nx->available()) return make_error(ErrorCode::NexusSignInRequired, "nexus", "Sign in to Nexus first.", "Open \"Sign in to Nexus\" and enter your personal key.");
    auto list = nx->files(meta.source.nexus_mod_id);
    if (!list.ok()) return list.error();
    const NexusFile* latest = nexus_latest_file(list.value(), meta);
    if (!latest) return make_error(ErrorCode::NotFound, name, "The file is no longer listed on the mod's Nexus page.", "Open the page.", {nexus_mod_page(meta.source.nexus_mod_id)});
    NexusInstallRequest rq;
    rq.mod_id = meta.source.nexus_mod_id;
    rq.mod_name = name;
    rq.replace = true;
    if (meta.variant >= 0 && size_t(meta.variant) < meta.variants.size()) rq.archive_variant_label = meta.variants[size_t(meta.variant)].label;
    NexusFilePick pick;
    pick.file_id = latest->file_id;
    pick.extra = !meta.source.extra.empty();
    pick.label = latest->name;
    pick.folder = name;
    rq.files.push_back(pick);
    return rq;
}

Result<NexusInstallRequest> Manager::nexus_update_request(const std::string& name) {
    std::lock_guard<std::mutex> lock(mu_);
    (void)apply_pending_unlocked();
    return nexus_update_request_unlocked(name);
}

Result<InstallOutcome> Manager::update_mod(const std::string& name, bool allow_unverified, const OpContext& ctx) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    (void)apply_pending_unlocked();
    auto it = state_.mods.find(name);
    if (it != state_.mods.end() && it->second.source.kind == "nexus" && it->second.source.nexus_mod_id > 0) {
        const ModMeta nmeta = it->second;
        if (auto st = refuse_while_running("updating \"" + name + "\""); !st.ok()) return st.error();
        auto built = nexus_update_request_unlocked(name);
        if (!built.ok()) return built.error();
        NexusInstallRequest rq = built.value();
        auto r = install_nexus_unlocked(rq, ctx, 0, 100);
        if (r.ok() && r->status == CatalogInstallOutcome::Status::NeedsVariant && !rq.archive_variant_label.empty()) {
            for (const ArchiveVariant& v : r->needs_variant.variants)
                if (v.label == rq.archive_variant_label) {
                    rq.archive_variant = v.index;
                    r = install_nexus_unlocked(rq, ctx, 0, 100);
                    break;
                }
        }
        if (!r.ok()) return r.error();
        if (r->status == CatalogInstallOutcome::Status::NeedsVariant) {
            InstallOutcome o;
            o.status = InstallOutcome::Status::NeedsVariant;
            o.analysis = r->needs_variant;
            return o;
        }
        return r->installed.front();
    }
    if (it == state_.mods.end() || (it->second.source.kind != "github" && it->second.source.kind != "generated") || it->second.source.repo.empty())
        return make_error(ErrorCode::Unsupported, name, "\"" + name + "\" was not installed from a place the manager can check for updates.", "Install the newer version from a file.");
    const ModMeta meta = it->second;
    if (auto st = refuse_while_running("updating \"" + name + "\""); !st.ok()) return st.error();

    if (meta.source.kind == "generated") {
        if (!catalog_) catalog_ = std::make_shared<const CatalogData>(load_catalogs(catalog_options_unlocked(false)));
        const CatalogEntry* e = catalog_->find(meta.source.catalog);
        if (!e) return make_error(ErrorCode::NotFound, name, "The catalog entry for \"" + name + "\" is not available, so it cannot be rebuilt.", "Refresh the catalog and try again.");
        EntryInstall w;
        w.entry = e;
        w.name = name;
        w.variant_id = meta.source.variant_id;
        w.options = parse_options(meta.source.options);
        w.replace = true;
        w.allow_unverified = allow_unverified;
        return install_generated_unlocked(w, ctx, 0, 100);
    }

    GithubInstallRequest g;
    g.repo = meta.source.repo;
    if (!catalog_) catalog_ = std::make_shared<const CatalogData>(load_catalogs(catalog_options_unlocked(false)));
    const NextVersion next = next_version(*catalog_, meta.source);
    const CatalogEntry* listed = next.entry;
    g.sha256 = next.sha256;
    g.certified = !meta.source.catalog.empty() && next.ours;
    std::string approved_asset;
    if (!g.sha256.empty()) {
        g.tag = listed->source.tag;
        approved_asset = listed->source.asset;
        for (const CatalogVariant& v : listed->variants)
            if (v.id == (meta.source.extra.empty() ? meta.source.variant_id : meta.source.extra) && !v.asset.empty()) approved_asset = v.asset;
    } else if (next.refused)
        return make_error(ErrorCode::NotApproved, name, "\"" + name + "\" is not on the list of checked mods any more, so there is nothing to update it to.", "Nothing was changed.",
                          {"\"" + name + "\" saiu da lista de mods conferidos, ent\xC3\xA3o n\xC3\xA3o h\xC3\xA1 vers\xC3\xA3o nova para instalar. Nada mudou."});
    g.asset = !approved_asset.empty() ? approved_asset : !meta.source.asset_pattern.empty() ? meta.source.asset_pattern : meta.source.asset;
    g.name = name;
    g.replace = true;
    g.allow_unverified = allow_unverified;
    g.catalog_id = meta.source.catalog;
    g.variant_id = meta.source.variant_id;
    g.extra_id = meta.source.extra;
    g.asset_pattern = meta.source.asset_pattern;
    auto r = install_github_unlocked(g, ctx, 0, 100);
    if (!r.ok() && r.error().code == ErrorCode::AssetNotFound && meta.source.asset_pattern.empty() && !g.asset.empty()) {
        g.asset.clear();   // the author renames the file with every version: take the release's only .zip
        r = install_github_unlocked(g, ctx, 0, 100);
    }
    if (r.ok() && r->status == InstallOutcome::Status::NeedsVariant && meta.variant >= 0 && size_t(meta.variant) < meta.variants.size()) {
        const std::string label = meta.variants[size_t(meta.variant)].label;
        for (const ArchiveVariant& v : r->analysis.variants)
            if (v.label == label) {
                g.variant = v.index;
                return install_github_unlocked(g, ctx, 0, 100);
            }
    }
    return r;
}

// ------------------------------------------------------------------------------------------------------- collections

Result<Collection> Manager::export_collection(const std::string& name, const std::string& author) {
    std::lock_guard<std::mutex> lock(mu_);
    (void)apply_pending_unlocked();
    auto views = list_unlocked(false);
    if (!views.ok()) return views.error();
    Collection c;
    c.name = name;
    c.author = author;
    std::map<std::string, size_t> by_catalog;   // catalog id -> item index
    for (const ModView& v : views.value()) {
        if (!v.meta.source.extra.empty()) continue;
        if (v.info.name == kMergedModName) continue;   // the pack the manager builds here is never part of a collection
        CollectionItem it;
        it.id = v.meta.source.catalog;
        it.name = v.info.name;
        it.version = v.meta.version;
        it.variant = v.meta.source.variant_id;
        it.options = v.meta.source.options;
        it.on = v.info.enabled;
        if (v.meta.source.kind == "randomizer") it.id = kRandomizerId;   // it travels as its code (in `options`), never as files
        if (!v.meta.source.repo.empty()) it.homepage = github_address(v.meta.source.repo);
        else if (v.meta.source.url.compare(0, 8, "https://") == 0 && v.meta.source.kind != "file") it.homepage = v.meta.source.url;
        if (!it.id.empty()) by_catalog[it.id] = c.items.size();
        c.items.push_back(std::move(it));
    }
    for (const ModView& v : views.value())
        if (!v.meta.source.extra.empty())
            if (auto f = by_catalog.find(v.meta.source.catalog); f != by_catalog.end()) c.items[f->second].extras.push_back(v.meta.source.extra);
    if (c.items.empty()) return make_error(ErrorCode::InvalidArgument, name, "There are no mods to share yet.", "Install a mod first.");
    return c;
}

Result<CollectionPlan> Manager::plan_collection(const Collection& collection) {
    std::lock_guard<std::mutex> lock(mu_);
    return plan_collection_unlocked(collection);
}

Result<CollectionPlan> Manager::plan_collection_unlocked(const Collection& collection) {
    if (auto st = validate_collection(collection); !st.ok()) return st.error();
    if (!catalog_) catalog_ = std::make_shared<const CatalogData>(load_catalogs(catalog_options_unlocked(false)));
    refresh_state_unlocked();
    std::error_code ec;
    CollectionPlan plan;
    plan.collection = collection;
    for (const CollectionItem& item : collection.items) {
        PlanItem p;
        p.item = item;
        p.name = item.name;
        p.homepage = item.homepage;
        if (item.id == kRandomizerId) {
            const RandoState have = randomizer_state_unlocked();
            auto code = rando_code_parse(item.options.compare(0, 5, "code=") == 0 ? item.options.substr(5) : std::string());
            p.name = kRandomizerModName;
            if (!code.ok()) {
                p.state = "unknown";
                p.note = code.error().message;
            } else if (have.foreign) {
                p.state = "unavailable";
                p.note = "Another mod already uses the name Item Randomizer.";
            } else if (have.installed && have.code_text == rando_code_text(code.value())) {
                p.state = "present";
            } else {
                p.state = "install";   // also over another code: playing together needs the same one
                ++plan.to_install;
            }
            plan.items.push_back(std::move(p));
            continue;
        }
        const CatalogEntry* e = item.id.empty() ? nullptr : catalog_->find(item.id);
        if (e) {
            p.name = e->name;
            if (p.homepage.empty()) p.homepage = e->homepage;
        }
        // is it installed? by catalog id first, then by folder name
        std::string have;
        for (const auto& [name, meta] : state_.mods)
            if (!item.id.empty() && meta.source.catalog == item.id && meta.source.extra.empty() && fs::is_directory(loc_.mods_dir / path_from_utf8(name), ec)) have = name;
        if (have.empty())
            for (const std::string& n : subfolder_names(loc_.mods_dir))
                if (ascii_lower(n) == ascii_lower(e ? e->folder_name() : item.name)) have = n;
        if (!have.empty()) {
            p.name = have;
            auto m = state_.mods.find(have);
            p.installed_version = m != state_.mods.end() ? m->second.version : std::string();
            bool comparable = false;
            const bool same = item.version == p.installed_version || (compare_versions(item.version, p.installed_version, &comparable) == 0 && comparable);
            const bool differs = !item.version.empty() && !p.installed_version.empty() && !same;
            p.state = differs ? "differs" : "present";
        } else if (item.id.compare(0, 6, "nexus-") == 0) {
            const int64_t mid = std::atoll(item.id.c_str() + 6);
            if (p.homepage.empty() && mid > 0) p.homepage = nexus_mod_page(mid);
            if (mid > 0 && nexus_unlocked()->available()) {
                p.state = "install";
                ++plan.to_install;
            } else {
                p.state = "page";
                p.note = "Open the mod's page on Nexus and download it there.";
            }
        } else if (e) {
            if (e->installable()) {
                p.state = "install";
                ++plan.to_install;
            } else {
                p.state = "unavailable";
                p.note = e->source.kind == "nexus" ? "Open the mod's page on Nexus and download it there." : "Only the author's page is available.";
            }
        } else {
            p.state = "unknown";
            p.note = "This mod is not in any catalog.";
        }
        plan.items.push_back(std::move(p));
    }
    return plan;
}

Status Manager::apply_collection_order_unlocked(const CollectionPlan& plan_in, const std::map<std::string, std::string>* folder_of) {
    const CollectionPlan* plan = &plan_in;
    // on / off and the order of the collection's mods (the other mods keep their places)
    auto ov = order_unlocked();
    if (!ov.ok()) return ov.error();
    std::vector<OrderEntry> next = ov->effective;
    std::vector<std::string> wanted;   // folder names, in the collection's order
    std::map<std::string, bool> on;
    const CatalogData& cat = *catalog_;
    for (const PlanItem& p : plan->items) {
        if (p.state == "unknown" || p.state == "unavailable") continue;
        std::string folder = p.name;
        if (p.state == "install") {
            std::map<std::string, std::string>::const_iterator made;
            if (folder_of && (made = folder_of->find(p.item.id)) != folder_of->end()) folder = made->second;   // what the install returned
            else if (const CatalogEntry* e = cat.find(p.item.id)) folder = e->folder_name();
            else folder = sanitize_mod_name(p.name);
        }
        bool exists = false;
        for (const OrderEntry& e : next)
            if (e.name == folder) exists = true;
        if (!exists) continue;
        wanted.push_back(folder);
        on[folder] = p.item.on;
    }
    std::vector<size_t> slots;
    for (size_t i = 0; i < next.size(); ++i)
        if (on.count(next[i].name)) slots.push_back(i);
    for (size_t k = 0; k < slots.size() && k < wanted.size(); ++k) next[slots[k]] = OrderEntry{wanted[k], on[wanted[k]]};
    bool queued = false;
    if (auto c = commit_order(next, &queued); !c.ok()) return c.error();
    return ok_status();
}

Status Manager::apply_collection_order(const Collection& collection) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    (void)apply_pending_unlocked();
    auto plan = plan_collection_unlocked(collection);   // after the installs: every mod reads as present, under its folder
    if (!plan.ok()) return plan.error();
    return apply_collection_order_unlocked(plan.value());
}

Result<CatalogInstallOutcome> Manager::install_collection(const Collection& collection, bool allow_unverified, const OpContext& ctx_in, bool defer_nexus) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    ++proc_lock_depth_;
    struct Depth_ { int& d; ~Depth_() { --d; } } depth_{proc_lock_depth_};
    (void)apply_pending_unlocked();
    auto plan = plan_collection_unlocked(collection);
    if (!plan.ok()) return plan.error();
    CatalogInstallOutcome out;
    std::vector<const PlanItem*> todo;
    for (const PlanItem& p : plan->items)
        if (p.state == "install") todo.push_back(&p);
    const size_t n = todo.size();
    std::map<std::string, std::string> folder_of;   // item id -> the folder its install really made (a name with ":" or "?" is changed on the way)
    for (size_t i = 0; i < n; ++i) {
        const PlanItem& p = *todo[i];
        if (p.item.id == kRandomizerId) {
            auto code = rando_code_parse(p.item.options.substr(5));   // the plan checked it
            auto r = randomizer_apply_unlocked(code.value(), p.item.on, ctx_in, 100.0 * double(i) / double(n), 100.0 * double(i + 1) / double(n));
            if (!r.ok()) {
                if (r.error().code == ErrorCode::Cancelled) return r.error();
                out.notes.push_back(r.error().message);
                continue;
            }
            folder_of[p.item.id] = r->install.name;
            out.names.push_back(r->install.name);
            out.installed.push_back(std::move(r->install));
            continue;
        }
        if (p.item.id.compare(0, 6, "nexus-") == 0) {
            NexusInstallRequest nr;
            nr.mod_id = std::atoll(p.item.id.c_str() + 6);
            nr.mod_name = p.name;
            nr.enable = p.item.on;
            if (p.item.options.compare(0, 8, "convert=") == 0) nr.archive_variant_label = p.item.options.substr(8);
            const double na = 100.0 * double(i) / double(n), nb = 100.0 * double(i + 1) / double(n);
            auto fl = nexus_unlocked()->files(nr.mod_id);
            if (!fl.ok()) return fl.error();
            NexusFilePick main_pick;
            main_pick.file_id = p.item.variant.empty() ? 0 : std::atoll(p.item.variant.c_str());
            if (main_pick.file_id <= 0) main_pick.file_id = main_nexus_file(fl.value());
            if (main_pick.file_id > 0) nr.files.push_back(main_pick);
            for (const std::string& x : p.item.extras) {
                NexusFilePick xp;
                xp.file_id = std::atoll(x.c_str());
                xp.extra = true;
                if (const NexusFile* f = fl->find(xp.file_id)) xp.label = f->name;
                if (xp.file_id > 0) nr.files.push_back(xp);
            }
            if (defer_nexus) {
                out.needs_website.push_back(std::move(nr));
                continue;
            }
            auto r = install_nexus_unlocked(nr, ctx_in, na, nb);
            if (!r.ok()) {
                if (r.error().code == ErrorCode::NexusNeedsWebsite) {
                    out.notes.push_back("\"" + p.name + "\" needs the Nexus website (free account): open its page and download it there.");
                    out.needs_website.push_back(nr);
                    continue;
                }
                return r.error();
            }
            if (r->status == CatalogInstallOutcome::Status::NeedsVariant)
                return make_error(ErrorCode::VariantRequired, p.name, "\"" + p.name + "\" has several versions inside its file, so it cannot be installed with a collection.", "Install it from the Explore tab, then open the collection again.");
            if (!r->names.empty()) folder_of[p.item.id] = r->names.front();
            for (auto& sname : r->names) out.names.push_back(sname);
            for (auto& inst : r->installed) out.installed.push_back(std::move(inst));
            continue;
        }
        CatalogInstallRequest rq;
        rq.id = p.item.id;
        rq.variant = p.item.variant;
        rq.extras = p.item.extras;
        rq.options = parse_options(p.item.options);
        rq.tag = p.item.version;
        rq.enable = p.item.on;
        rq.allow_unverified = allow_unverified;
        const double a = 100.0 * double(i) / double(n), b = 100.0 * double(i + 1) / double(n);
        auto r = install_catalog_unlocked(rq, ctx_in, a, b);
        if (!r.ok()) return r.error();
        if (r->status == CatalogInstallOutcome::Status::NeedsVariant)
            return make_error(ErrorCode::VariantRequired, p.name, "\"" + p.name + "\" has several versions inside its file, so it cannot be installed with a collection.", "Install it from the Explore tab, then open the collection again.");
        for (auto& s : r->names) out.names.push_back(s);
        for (auto& s : r->skipped) out.skipped.push_back(s);
        for (auto& s : r->notes) out.notes.push_back(s);
        for (auto& s : r->installed) out.installed.push_back(std::move(s));
    }
    if (auto st = apply_collection_order_unlocked(plan.value(), &folder_of); !st.ok()) return st.error();
    ctx_in.report_step("finish", 100, 100, 1, 1, collection.name);
    return out;
}

}  // namespace desmm
