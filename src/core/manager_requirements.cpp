// SPDX-License-Identifier: MIT
// The manager's side of requirements: the saved answers (<manager>/requirements/cache.json), what is installed, the
// plan and the check. See requirements.hpp and docs/requirements.md.
#include <algorithm>
#include <cstdlib>

#include "desmm/manager.hpp"
#include "desmm/util.hpp"

namespace fs = std::filesystem;

namespace desmm {

namespace {

constexpr int64_t kRequirementsTtl = 24 * 3600;

std::map<int64_t, ModRequirementInfo> load_cache(const fs::path& file) {
    auto text = read_text_file(file, 4u << 20);
    if (!text.ok()) return {};
    auto j = Json::parse(text.value(), 4u << 20);
    return j.ok() ? requirement_cache_from_json(j.value()) : std::map<int64_t, ModRequirementInfo>{};
}

void save_cache(const fs::path& file, const std::map<int64_t, ModRequirementInfo>& m) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    (void)write_file_atomic(file, requirement_cache_to_json(m).dump());
}

}  // namespace

const NexusFile* pick_main_file(const NexusFileList& files) {
    for (const NexusFile& f : files.files)
        if (f.primary && f.is_main()) return &f;
    for (const NexusFile& f : files.files)
        if (f.is_main()) return &f;
    for (const NexusFile& f : files.files)
        if (f.primary) return &f;
    return files.files.size() == 1 ? &files.files.front() : nullptr;
}

Result<std::map<int64_t, InstalledNexusMod>> Manager::nexus_installed() {
    auto views = list();
    if (!views.ok()) return views.error();
    std::map<int64_t, InstalledNexusMod> out;
    for (const ModView& v : views.value()) {
        const ModSource& s = v.meta.source;
        if (!s.extra.empty()) continue;   // an optional file is not the mod
        int64_t id = s.kind == "nexus" ? s.nexus_mod_id : 0;
        if (id <= 0 && s.catalog.rfind("nexus-", 0) == 0) id = std::atoll(s.catalog.c_str() + 6);
        if (id <= 0 && s.kind == "file") id = guess_mod_id_from_file_name(s.asset);   // a hand-downloaded file keeps Nexus's name
        if (id <= 0) continue;
        auto it = out.find(id);
        if (it == out.end() || (!it->second.enabled && v.info.enabled)) out[id] = {v.info.name, v.info.enabled};
    }
    return out;
}

Result<RequirementPlan> Manager::plan_requirements(const std::vector<int64_t>& roots, const std::set<int64_t>& skip) {
    if (roots.empty()) return make_error(ErrorCode::InvalidArgument, "requirements", "There is no mod to look at.", "");
    for (int64_t id : roots)
        if (id <= 0) return make_error(ErrorCode::InvalidArgument, "requirements", "That is not a Nexus mod number.", "");
    auto installed = nexus_installed();
    if (!installed.ok()) return installed.error();

    INexusSource* nx = nullptr;
    NexusClient* client = nullptr;
    fs::path cache_file;
    PlanInput in;
    int64_t t = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        nx = nexus_unlocked();
        if (!opt_.nexus) client = nexus_client_unlocked();
        cache_file = loc_.manager_dir / "requirements" / "cache.json";
        if (loc_.version_known) in.soulbrandt_version = loc_.version;
        t = now();
    }
    in.roots = roots;
    in.installed = installed.value();
    in.skip = skip;

    std::map<int64_t, ModRequirementInfo> cache = load_cache(cache_file);
    bool dirty = false;
    // page text is read only for the one mod the player opened or installs, never for a whole collection
    const int64_t opened = roots.size() == 1 ? roots.front() : 0;
    in.lookup = [&](const std::vector<int64_t>& ids) {
        std::vector<int64_t> stale;
        for (int64_t id : ids) {
            auto it = cache.find(id);
            if (it == cache.end() || !it->second.official_checked || t - it->second.fetched_at > kRequirementsTtl) stale.push_back(id);
        }
        for (size_t at = 0; client && at < stale.size(); at += 20) {
            const std::vector<int64_t> part(stale.begin() + at, stale.begin() + std::min(stale.size(), at + 20));
            auto answer = client->graphql(requirements_query(part));
            if (!answer.ok()) break;   // offline or slowed down: the saved answers are used, installing goes on
            auto parsed = parse_requirements_answer(answer.value(), part);
            if (!parsed.ok()) break;
            for (auto& [id, info] : parsed.value()) {
                auto& old = cache[id];
                info.page_checked = old.page_checked;
                info.page_mentions = old.page_mentions;
                info.fetched_at = t;
                old = info;
                dirty = true;
            }
        }
        std::map<int64_t, ModRequirementInfo> out;
        for (int64_t id : ids) {
            if (id == opened) {
                if (auto page = nx->mod(id); page.ok()) {
                    auto& e = cache[id];
                    e.mod_id = id;
                    if (e.name.empty()) e.name = page->info.name;
                    e.page_checked = true;
                    e.page_mentions = page_requirement_mentions(page->raw_description, id);
                    dirty = true;
                }
            }
            if (auto it = cache.find(id); it != cache.end()) out[id] = it->second;
        }
        return out;
    };

    RequirementPlan plan = build_requirement_plan(RequirementData::builtin(), in);
    if (dirty) save_cache(cache_file, cache);

    // sizes, for the screen (needs the key; without it they stay unknown)
    if (nx->available())
        for (PlanEntry& e : plan.steps) {
            if (e.action != ReqAction::Install) continue;
            auto files = nx->files(e.mod_id);
            if (!files.ok()) continue;
            if (const NexusFile* f = pick_main_file(files.value())) e.size_bytes = f->size_bytes;
        }
    return plan;
}

Result<std::vector<InstalledIssue>> Manager::check_requirements() {
    auto installed = nexus_installed();
    if (!installed.ok()) return installed.error();
    fs::path cache_file;
    std::string version;
    {
        std::lock_guard<std::mutex> lock(mu_);
        cache_file = loc_.manager_dir / "requirements" / "cache.json";
        if (loc_.version_known) version = loc_.version;
    }
    return check_installed_requirements(RequirementData::builtin(), installed.value(), load_cache(cache_file), version);
}

Status Manager::drop_restore_point_if_unused(const std::string& id) {
    std::lock_guard<std::mutex> lock(mu_);
    ProcessLock plock_;
    if (Diagnostic why_; !lock_for_change(plock_, &why_)) return why_;
    auto p = restore_->get(id);
    if (!p.ok()) return p.error();
    if (!p->displaced.empty()) return ok_status();   // it holds an older copy of a mod: it stays
    return restore_->remove(id);
}

}  // namespace desmm
