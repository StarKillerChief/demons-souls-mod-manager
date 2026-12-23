// SPDX-License-Identifier: MIT
// What a Nexus mod needs before it works, what Soulbrandt already does by itself, the ordered install plan and the
// check of installed mods. See docs/requirements.md.
//
// Three sources, and every answer says which one it is:
//   official  Nexus GraphQL v2 `legacyMods { modRequirements }` (no key);
//   page      links in the mod page's text, in a sentence that says it is required. Only ever "mentioned";
//   curated   data/requirements_curated.json, reviewed by us. It wins over the other two.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "desmm/error.hpp"
#include "desmm/json.hpp"

namespace desmm {

inline constexpr int64_t kNexusGameId = 2952;   // demonssouls

enum class ReqSource { Official, Page, Curated, Chosen };   // Chosen: the mod the player asked for
const char* to_string(ReqSource s);

// --- what Soulbrandt already does ------------------------------------------------------------------------------------------

struct SoulbrandtCovers {
    int64_t mod_id = 0;
    bool whole = true;          // false: only part of what the mod does is covered, so it is never skipped
    bool confirmed = false;     // false: "likely", the player is told and chooses
    std::string since;          // the Soulbrandt version it holds from
    std::string pt, en;         // the short reason
    std::string evidence;
};

struct CuratedRequirement {
    int64_t mod_id = 0;
    std::string name;
    std::string works_without_since;   // from this Soulbrandt on, we tested the mod without it: not needed
};
struct CuratedMod {
    std::string name;
    std::vector<std::string> handled;   // tools from outside Nexus its page asks for and the Mod Manager replaces
    std::vector<CuratedRequirement> required;
    std::set<int64_t> not_required;   // the other sources list it, we checked that it is not needed
};

struct RequirementData {
    std::map<int64_t, SoulbrandtCovers> covers;
    std::map<int64_t, CuratedMod> curated;
    /// From the two data files' texts.
    static Result<RequirementData> parse(const std::string& curated_json, const std::string& covers_json);
    /// The data compiled into the program.
    static const RequirementData& builtin();
};

/// What Soulbrandt `version` does by itself for this mod. A version that is unknown, or older than `since`, turns a
/// "confirmed" entry into "likely" (the player chooses); it is never shown as a fact then.
std::optional<SoulbrandtCovers> soulbrandt_covers(const RequirementData& data, int64_t mod_id, const std::string& version);

// --- the sources -----------------------------------------------------------------------------------------------------------

struct OfficialRequirement {
    int64_t mod_id = 0;         // 0 for an external one
    int64_t game_id = 0;
    std::string name, url, notes;
    bool external = false;
};

/// What we know about one Nexus mod.
struct ModRequirementInfo {
    int64_t mod_id = 0;
    std::string name;
    bool official_checked = false;   // Nexus answered (or a saved answer was used)
    bool removed = false;            // Nexus answered and there is no published mod with this number
    std::vector<OfficialRequirement> official;
    bool page_checked = false;
    std::vector<int64_t> page_mentions;
    int64_t fetched_at = 0;
};

/// The GraphQL query for these mods (at most 20).
std::string requirements_query(const std::vector<int64_t>& ids);
/// The answer to that query. Every id asked for is in the result (`removed` when Nexus left it out).
Result<std::map<int64_t, ModRequirementInfo>> parse_requirements_answer(const std::string& json, const std::vector<int64_t>& ids);
/// The mods a page says are required: links to demonssouls/mods/<id> inside a sentence that says so. Conservative: a
/// sentence that is conditional, a recommendation or a credit gives nothing.
std::vector<int64_t> page_requirement_mentions(const std::string& raw_description, int64_t self_id);

// --- the plan --------------------------------------------------------------------------------------------------------------

enum class ReqAction {
    Install,       // download and install
    Enable,        // installed but off
    Installed,     // installed and on
    NotNeeded,     // Soulbrandt does it (confirmed), or it is about RPCS3 / a PS3
    Mentioned,     // only the page's text says so: never installed by itself
    External,      // outside Nexus's Demon's Souls mods: the player decides
    Unavailable,   // the number is wrong or the mod was removed, or it is another game's mod
};
const char* to_string(ReqAction a);

struct PlanEntry {
    int64_t mod_id = 0;
    std::string name;
    ReqAction action = ReqAction::Install;
    ReqSource source = ReqSource::Official;
    bool is_main = false;               // one of the mods the player asked for
    bool likely_covered = false;        // Soulbrandt may already do it: the player chooses
    bool skipped_by_player = false;
    std::string covered_pt, covered_en; // the reason, when Soulbrandt covers all or part of it
    bool covered_part = false;
    bool by_manager = false;             // NotNeeded because the Mod Manager does that step itself
    bool tested_without = false;         // NotNeeded because a test on Soulbrandt worked without it
    std::string url, notes;
    std::string folder;                 // installed: its mods folder
    std::vector<int64_t> needed_by;
    std::vector<int64_t> needs;         // direct requirements (to install, enable, or already there)
    uint64_t size_bytes = 0;            // of the file that would be downloaded, when known (needs the key)
};

struct RequirementPlan {
    std::vector<PlanEntry> steps;       // Install / Enable, in order: the deepest requirement first, the chosen mod last
    std::vector<PlanEntry> others;      // everything else, for the screen
    bool complete = true;               // false: a source could not be read (offline); installing is never blocked
    bool cycle = false;                 // two mods require each other; each appears once
};

struct InstalledNexusMod {
    std::string folder;
    bool enabled = false;
};

struct PlanInput {
    std::vector<int64_t> roots;                        // the mod the player chose, or a collection's mods
    std::map<int64_t, InstalledNexusMod> installed;    // by Nexus mod id
    std::set<int64_t> skip;                            // "likely" ones the player said not to install
    std::string soulbrandt_version;
    /// What is known about these mods (cache, network). A missing entry means "could not be read".
    std::function<std::map<int64_t, ModRequirementInfo>(const std::vector<int64_t>&)> lookup;
};

RequirementPlan build_requirement_plan(const RequirementData& data, const PlanInput& in);

// --- installed mods --------------------------------------------------------------------------------------------------------

struct MissingRequirement {
    int64_t mod_id = 0;
    std::string name;
    ReqSource source = ReqSource::Official;
    bool installed_but_off = false;
    bool likely_covered = false;        // Soulbrandt may already do it
    std::string folder;                 // when installed but off
};
struct InstalledIssue {
    std::string folder;
    int64_t mod_id = 0;
    bool enabled = false;
    std::vector<MissingRequirement> missing;
    std::vector<std::pair<int64_t, std::string>> present;   // the requirements it does have (id, name)
};

/// Which installed mods lack a requirement or have one turned off, from stored data only (no network). Page mentions
/// are not requirements and are not reported.
std::vector<InstalledIssue> check_installed_requirements(const RequirementData& data, const std::map<int64_t, InstalledNexusMod>& installed,
                                                         const std::map<int64_t, ModRequirementInfo>& known, const std::string& soulbrandt_version);

// --- the saved answers -----------------------------------------------------------------------------------------------------

Json requirement_cache_to_json(const std::map<int64_t, ModRequirementInfo>& m);
std::map<int64_t, ModRequirementInfo> requirement_cache_from_json(const Json& j);

Json to_json(const PlanEntry& e);
Json to_json(const RequirementPlan& p);
Json to_json(const std::vector<InstalledIssue>& v);

}  // namespace desmm
