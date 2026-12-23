// SPDX-License-Identifier: MIT
// Requirements of Nexus mods: data, sources, the plan and the check of installed mods. No network here except the
// NexusClient::graphql call at the end. See requirements.hpp and docs/requirements.md.
#include "desmm/requirements.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "desmm/locator.hpp"
#include "desmm/nexus.hpp"
#include "desmm/util.hpp"

namespace desmm {

namespace {

int64_t id_of(const Json& j, const char* key) {
    const Json* v = j.get(key);
    if (!v) return 0;
    if (v->is_string()) return std::atoll(v->string.c_str());
    return j.int_or(key);
}

bool contains(const std::string& s, const char* w) { return s.find(w) != std::string::npos; }

// A requirement that only makes sense on the emulator or a modded console.
bool emulator_or_console(const std::string& name, const std::string& url) {
    const std::string s = ascii_lower(name + " " + url);
    for (const char* w : {"rpcs3", "jailbr", "custom firmware", "cfw", "webman", "multiman", "rpcn", "ps3 firmware"})
        if (contains(s, w)) return true;
    return false;
}

void replace_all(std::string& s, const std::string& from, const std::string& to) {
    for (size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size())) s.replace(at, from.size(), to);
}

// BBCode / HTML to lower-case text that keeps link addresses: "[url=X]label[/url]" becomes "label X".
std::string linkable_text(const std::string& raw) {
    const std::string in = ascii_lower(raw);
    std::string out, pending;
    for (size_t i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (c == '[') {
            const size_t close = in.find(']', i + 1);
            if (close != std::string::npos && close - i <= 600) {
                const std::string tag = in.substr(i + 1, close - i - 1);
                if (tag.rfind("url=", 0) == 0) pending = tag.substr(4);
                else if (tag == "/url") {
                    out += " " + pending + " ";
                    pending.clear();
                } else if (tag == "img") {
                    const size_t e = in.find("[/img]", close);
                    if (e != std::string::npos) {
                        i = e + 5;
                        continue;
                    }
                } else if (tag == "*" || tag == "/list" || tag == "/quote" || tag == "line") {
                    out += "\n";
                }
                i = close;
                continue;
            }
        } else if (c == '<') {
            const size_t close = in.find('>', i + 1);
            if (close != std::string::npos && close - i <= 600) {
                const std::string tag = in.substr(i + 1, close - i - 1);
                if (tag.rfind("br", 0) == 0 || tag.rfind("/p", 0) == 0 || tag.rfind("/li", 0) == 0 || tag.rfind("li", 0) == 0 || tag.rfind("/div", 0) == 0)
                    out += "\n";
                else if (const size_t h = tag.find("href=\""); h != std::string::npos) {
                    const size_t q = tag.find('"', h + 6);
                    if (q != std::string::npos) out += " " + tag.substr(h + 6, q - h - 6) + " ";
                }
                i = close;
                continue;
            }
        }
        out.push_back(c);
    }
    replace_all(out, "&#92;", "\\");
    replace_all(out, "&nbsp;", " ");
    return out;
}

std::vector<std::string> sentences(const std::string& text) {
    std::vector<std::string> out;
    std::string cur;
    for (size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        const bool end = c == '\n' || ((c == '.' || c == '!' || c == '?') && (i + 1 >= text.size() || std::isspace(static_cast<unsigned char>(text[i + 1]))));
        if (end) {
            out.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    out.push_back(cur);
    return out;
}

bool says_required(const std::string& sentence) {
    std::string words = " ";
    // the words without the addresses (an address may hold "need" or "if")
    size_t i = 0;
    while (i < sentence.size()) {
        if (sentence.compare(i, 4, "http") == 0) {
            while (i < sentence.size() && !std::isspace(static_cast<unsigned char>(sentence[i]))) ++i;
            continue;
        }
        const unsigned char c = static_cast<unsigned char>(sentence[i++]);
        words.push_back(std::isalpha(c) || c == '\'' ? char(c) : ' ');
    }
    words.push_back(' ');
    for (const char* no : {" not ", " no ", " don't ", " dont ", " doesn't ", " isn't ", " without ", " if ", " optional", " recommend", " credit", " thank", " compatib", " might ", " can ", " like "})
        if (contains(words, no)) return false;
    for (const char* yes : {" required ", " requires ", " require ", " needs ", " need ", " first install ", " must install ", " requirement "})
        if (contains(words, yes)) return true;
    // "install X first"
    const size_t at = words.find(" install");
    return at != std::string::npos && words.find(" first ", at) != std::string::npos;
}

}  // namespace

const char* to_string(ReqSource s) {
    switch (s) {
        case ReqSource::Official: return "official";
        case ReqSource::Page: return "page";
        case ReqSource::Curated: return "curated";
        case ReqSource::Chosen: return "chosen";
    }
    return "official";
}

const char* to_string(ReqAction a) {
    switch (a) {
        case ReqAction::Install: return "install";
        case ReqAction::Enable: return "enable";
        case ReqAction::Installed: return "installed";
        case ReqAction::NotNeeded: return "not_needed";
        case ReqAction::Mentioned: return "mentioned";
        case ReqAction::External: return "external";
        case ReqAction::Unavailable: return "unavailable";
    }
    return "install";
}

// ------------------------------------------------------------------------------------------------------------------ data

Result<RequirementData> RequirementData::parse(const std::string& curated_json, const std::string& covers_json) {
    auto bad = [] { return make_error(ErrorCode::InvalidArgument, "requirements", "The requirements data could not be read.", ""); };
    auto a = Json::parse(curated_json);
    auto b = Json::parse(covers_json);
    if (!a.ok() || !b.ok() || !a->is_object() || !b->is_object()) return bad();
    const Json* mods = a->get("mods");
    const Json* list = b->get("mods");
    if (!mods || !mods->is_object() || !list || !list->is_array()) return bad();
    RequirementData d;
    for (const auto& [key, v] : mods->object) {
        const int64_t id = std::atoll(key.c_str());
        if (id <= 0 || !v.is_object()) return bad();
        CuratedMod m;
        m.name = v.str("name");
        if (const Json* r = v.get("requires"); r && r->is_array())
            for (const Json& e : r->array) {
                if (id_of(e, "mod") <= 0) return bad();
                std::string since;
                if (const Json* w = e.get("works_without"); w && w->is_object()) {
                    since = w->str("since");
                    if (since.empty() || w->str("reason").empty()) return bad();
                }
                m.required.push_back({id_of(e, "mod"), e.str("name"), since});
            }
        if (const Json* n = v.get("not_required"); n && n->is_array())
            for (const Json& e : n->array) m.not_required.insert(e.integer);
        if (const Json* h = v.get("handled"); h && h->is_array())
            for (const Json& e : h->array) m.handled.push_back(e.str("name"));
        d.curated[id] = std::move(m);
    }
    for (const Json& e : list->array) {
        SoulbrandtCovers c;
        c.mod_id = id_of(e, "id");
        const std::string covers = e.str("covers"), status = e.str("status");
        c.whole = covers == "all";
        c.confirmed = status == "confirmed";
        c.since = e.str("since");
        c.pt = e.str("pt");
        c.en = e.str("en");
        c.evidence = e.str("evidence");
        if (c.mod_id <= 0 || (covers != "all" && covers != "part") || (status != "confirmed" && status != "likely") || c.since.empty() || c.pt.empty() || c.en.empty() || c.evidence.empty() ||
            d.covers.count(c.mod_id))
            return bad();
        d.covers[c.mod_id] = std::move(c);
    }
    return d;
}

std::optional<SoulbrandtCovers> soulbrandt_covers(const RequirementData& data, int64_t mod_id, const std::string& version) {
    auto it = data.covers.find(mod_id);
    if (it == data.covers.end()) return std::nullopt;
    SoulbrandtCovers c = it->second;
    if (!parse_version_core(version) || compare_version_core(version, c.since) < 0) c.confirmed = false;
    return c;
}

// --------------------------------------------------------------------------------------------------------------- sources

std::string requirements_query(const std::vector<int64_t>& ids) {
    std::string list;
    for (int64_t id : ids) list += std::string(list.empty() ? "" : ",") + "{gameId:" + std::to_string(kNexusGameId) + ",modId:" + std::to_string(id) + "}";
    return "{legacyMods(ids:[" + list + "]){nodes{modId name status modRequirements{nexusRequirements{nodes{modId modName gameId url notes externalRequirement}}}}}}";
}

Result<std::map<int64_t, ModRequirementInfo>> parse_requirements_answer(const std::string& json, const std::vector<int64_t>& ids) {
    auto bad = [] { return make_error(ErrorCode::NexusBadAnswer, "nexus", "Nexus's answer (requirements) could not be understood.", "Try again later."); };
    auto j = Json::parse(json);
    if (!j.ok() || !j->is_object() || j->get("errors")) return bad();
    const Json* data = j->get("data");
    const Json* mods = data ? data->get("legacyMods") : nullptr;
    const Json* nodes = mods ? mods->get("nodes") : nullptr;
    if (!nodes || !nodes->is_array()) return bad();
    std::map<int64_t, ModRequirementInfo> out;
    for (int64_t id : ids) {
        ModRequirementInfo i;
        i.mod_id = id;
        i.official_checked = true;
        i.removed = true;
        out[id] = i;
    }
    for (const Json& n : nodes->array) {
        auto it = out.find(id_of(n, "modId"));
        if (it == out.end()) continue;
        ModRequirementInfo& i = it->second;
        i.name = n.str("name");
        const std::string status = n.str("status");
        i.removed = !status.empty() && status != "published";
        const Json* mr = n.get("modRequirements");
        const Json* nr = mr ? mr->get("nexusRequirements") : nullptr;
        const Json* list = nr ? nr->get("nodes") : nullptr;
        if (!list || !list->is_array()) return bad();
        for (const Json& r : list->array) {
            OfficialRequirement q;
            q.external = r.bool_or("externalRequirement");
            q.mod_id = q.external ? 0 : id_of(r, "modId");
            q.game_id = id_of(r, "gameId");
            q.name = r.str("modName");
            q.url = r.str("url");
            q.notes = r.str("notes");
            if (q.external || q.mod_id > 0) i.official.push_back(std::move(q));
        }
    }
    return out;
}

std::vector<int64_t> page_requirement_mentions(const std::string& raw_description, int64_t self_id) {
    std::vector<int64_t> out;
    const std::string head = std::string("nexusmods.com/") + kNexusGameDomain + "/mods/";
    for (const std::string& s : sentences(linkable_text(raw_description))) {
        if (!contains(s, head.c_str()) || !says_required(s)) continue;
        for (size_t at = s.find(head); at != std::string::npos; at = s.find(head, at + 1)) {
            const int64_t id = std::atoll(s.c_str() + at + head.size());
            if (id > 0 && id != self_id && std::find(out.begin(), out.end(), id) == out.end()) out.push_back(id);
        }
    }
    return out;
}

// ------------------------------------------------------------------------------------------------------------------ plan

namespace {

struct Edge {
    int64_t mod_id = 0;
    ReqSource source = ReqSource::Official;
    std::string name, url, notes;
};

// The required mods of `id` from curated and official data (curated wins), and what is listed but not to be installed.
bool works_without(const CuratedRequirement& r, const std::string& version) {
    return !r.works_without_since.empty() && parse_version_core(version) && compare_version_core(version, r.works_without_since) >= 0;
}

void edges_of(const RequirementData& data, int64_t id, const ModRequirementInfo* info, const std::string& version, std::vector<Edge>* required,
              std::vector<PlanEntry>* aside) {
    const CuratedMod* cur = nullptr;
    if (auto it = data.curated.find(id); it != data.curated.end()) cur = &it->second;
    std::set<int64_t> seen{id};
    if (cur)
        for (const CuratedRequirement& r : cur->required)
            if (seen.insert(r.mod_id).second) {
                if (!works_without(r, version)) {
                    required->push_back({r.mod_id, ReqSource::Curated, r.name, {}, {}});
                    continue;
                }
                PlanEntry e;
                e.mod_id = r.mod_id;
                e.name = r.name;
                e.url = nexus_mod_page(r.mod_id);
                e.source = ReqSource::Curated;
                e.action = ReqAction::NotNeeded;
                e.tested_without = true;
                e.needed_by = {id};
                aside->push_back(std::move(e));
            }
    if (!info) return;
    for (const OfficialRequirement& r : info->official) {
        if (r.external && cur && std::any_of(cur->handled.begin(), cur->handled.end(), [&](const std::string& h) { return contains(ascii_lower(r.name + " " + r.url), ascii_lower(h).c_str()); }))
            continue;   // listed once, by the walk below
        PlanEntry e;
        e.name = r.name;
        e.url = r.url;
        e.notes = r.notes;
        e.source = ReqSource::Official;
        e.needed_by = {id};
        if (r.external) {
            e.action = emulator_or_console(r.name, r.url) ? ReqAction::NotNeeded : ReqAction::External;
            aside->push_back(e);
        } else if (cur && cur->not_required.count(r.mod_id)) {
            continue;
        } else if (r.game_id != 0 && r.game_id != kNexusGameId) {
            e.mod_id = r.mod_id;
            e.action = ReqAction::Unavailable;
            e.notes = "other_game";
            aside->push_back(e);
        } else if (seen.insert(r.mod_id).second) {
            required->push_back({r.mod_id, ReqSource::Official, r.name, r.url, r.notes});
        }
    }
}

void note_covered(PlanEntry& e, const std::optional<SoulbrandtCovers>& c) {
    if (!c) return;
    e.covered_pt = c->pt;
    e.covered_en = c->en;
    e.covered_part = !c->whole;
    e.likely_covered = c->whole && !c->confirmed;
}

struct Walk {
    const RequirementData& data;
    const PlanInput& in;
    RequirementPlan plan;
    std::map<int64_t, ModRequirementInfo> known;
    std::set<int64_t> done, open;
    std::map<int64_t, std::vector<int64_t>> needed_by;

    const ModRequirementInfo* info(int64_t id) const {
        auto it = known.find(id);
        return it == known.end() ? nullptr : &it->second;
    }

    bool is_root(int64_t id) const { return std::find(in.roots.begin(), in.roots.end(), id) != in.roots.end(); }

    bool stops(int64_t id) const {   // not to be installed, so its own requirements do not matter
        if (is_root(id) || in.installed.count(id)) return false;
        const auto c = soulbrandt_covers(data, id, in.soulbrandt_version);
        return c && c->whole && (c->confirmed || in.skip.count(id));
    }

    void read_all() {   // level by level, so each level is one question to Nexus
        std::vector<int64_t> level = in.roots;
        std::set<int64_t> asked(level.begin(), level.end());
        for (int depth = 0; !level.empty() && depth < 16 && asked.size() <= 100; ++depth) {
            if (in.lookup)
                for (auto& [id, i] : in.lookup(level)) known[id] = i;
            std::vector<int64_t> next;
            for (int64_t id : level) {
                const ModRequirementInfo* i = info(id);
                if (!i || !i->official_checked) plan.complete = false;
                if (stops(id)) continue;
                std::vector<Edge> req;
                std::vector<PlanEntry> aside;
                edges_of(data, id, i, in.soulbrandt_version, &req, &aside);
                for (const Edge& e : req)
                    if (asked.insert(e.mod_id).second) next.push_back(e.mod_id);
            }
            level = std::move(next);
        }
    }

    void visit(int64_t id, const Edge* via) {
        if (done.count(id)) return;
        if (!open.insert(id).second) {
            plan.cycle = true;
            return;
        }
        const ModRequirementInfo* i = info(id);
        const bool root = is_root(id);
        PlanEntry e;
        e.mod_id = id;
        e.is_main = root;
        e.source = via ? via->source : ReqSource::Chosen;
        if (via) {
            e.name = via->name;
            e.url = via->url;
            e.notes = via->notes;
        }
        if (i && !i->name.empty()) e.name = i->name;
        if (e.name.empty())
            if (auto c = data.curated.find(id); c != data.curated.end()) e.name = c->second.name;
        if (e.url.empty()) e.url = nexus_mod_page(id);
        const auto covers = soulbrandt_covers(data, id, in.soulbrandt_version);
        note_covered(e, covers);

        std::vector<Edge> req;
        std::vector<PlanEntry> aside;
        if (!stops(id)) edges_of(data, id, i, in.soulbrandt_version, &req, &aside);
        for (PlanEntry& a : aside) plan.others.push_back(a);
        if (auto c = data.curated.find(id); c != data.curated.end())
            for (const std::string& tool : c->second.handled) {
                PlanEntry h;
                h.name = tool;
                h.source = ReqSource::Curated;
                h.action = ReqAction::NotNeeded;
                h.by_manager = true;
                h.needed_by = {id};
                plan.others.push_back(std::move(h));
            }
        for (const Edge& r : req) {
            needed_by[r.mod_id].push_back(id);
            visit(r.mod_id, &r);
        }

        const auto have = in.installed.find(id);
        if (have != in.installed.end()) {
            e.folder = have->second.folder;
            e.action = have->second.enabled ? ReqAction::Installed : ReqAction::Enable;
            // a requirement Soulbrandt covers is not turned back on for the player
            if (e.action == ReqAction::Enable && !root && covers && covers->whole && covers->confirmed) e.action = ReqAction::NotNeeded;
        } else if (stops(id)) {
            e.action = ReqAction::NotNeeded;
            e.skipped_by_player = !(covers && covers->confirmed);
        } else if (i && i->removed) {
            e.action = ReqAction::Unavailable;
            e.notes = "removed";
        } else {
            e.action = ReqAction::Install;
        }
        for (const Edge& r : req) e.needs.push_back(r.mod_id);
        if (e.action == ReqAction::Install || e.action == ReqAction::Enable) plan.steps.push_back(e);
        else plan.others.push_back(e);
        open.erase(id);
        done.insert(id);
    }
};

}  // namespace

RequirementPlan build_requirement_plan(const RequirementData& data, const PlanInput& in) {
    Walk w{data, in, {}, {}, {}, {}, {}};
    w.read_all();
    for (int64_t id : in.roots) w.visit(id, nullptr);
    for (auto* list : {&w.plan.steps, &w.plan.others})
        for (PlanEntry& e : *list)
            if (e.mod_id > 0 && e.needed_by.empty()) e.needed_by = w.needed_by[e.mod_id];
    // mods the page's text mentions: listed, never installed by themselves
    for (int64_t root : in.roots) {
        const ModRequirementInfo* i = w.info(root);
        if (!i) continue;
        const auto cur = data.curated.find(root);
        for (int64_t id : i->page_mentions) {
            if (w.done.count(id) || (cur != data.curated.end() && cur->second.not_required.count(id))) continue;
            if (cur != data.curated.end() && std::any_of(cur->second.required.begin(), cur->second.required.end(), [&](const CuratedRequirement& r) {
                    return r.mod_id == id && works_without(r, in.soulbrandt_version);
                }))
                continue;   // listed already, as not needed
            PlanEntry e;
            e.mod_id = id;
            e.source = ReqSource::Page;
            e.action = ReqAction::Mentioned;
            e.url = nexus_mod_page(id);
            e.needed_by = {root};
            if (auto h = in.installed.find(id); h != in.installed.end()) e.folder = h->second.folder;
            if (auto c = data.curated.find(id); c != data.curated.end()) e.name = c->second.name;
            note_covered(e, soulbrandt_covers(data, id, in.soulbrandt_version));
            w.done.insert(id);
            w.plan.others.push_back(std::move(e));
        }
    }
    return w.plan;
}

std::vector<InstalledIssue> check_installed_requirements(const RequirementData& data, const std::map<int64_t, InstalledNexusMod>& installed,
                                                         const std::map<int64_t, ModRequirementInfo>& known, const std::string& version) {
    std::vector<InstalledIssue> out;
    for (const auto& [id, mod] : installed) {
        auto k = known.find(id);
        std::vector<Edge> req;
        std::vector<PlanEntry> aside;
        edges_of(data, id, k == known.end() ? nullptr : &k->second, version, &req, &aside);
        InstalledIssue issue;
        issue.folder = mod.folder;
        issue.mod_id = id;
        issue.enabled = mod.enabled;
        for (const Edge& r : req) {
            const auto c = soulbrandt_covers(data, r.mod_id, version);
            if (c && c->whole && c->confirmed) continue;
            const auto have = installed.find(r.mod_id);
            if (have != installed.end() && have->second.enabled) {
                auto other = known.find(r.mod_id);
                issue.present.emplace_back(r.mod_id, other != known.end() && !other->second.name.empty() ? other->second.name : r.name);
                continue;
            }
            MissingRequirement m;
            m.mod_id = r.mod_id;
            m.name = r.name;
            if (auto other = known.find(r.mod_id); other != known.end() && !other->second.name.empty()) m.name = other->second.name;
            m.source = r.source;
            m.likely_covered = c && c->whole;
            if (have != installed.end()) {
                m.installed_but_off = true;
                m.folder = have->second.folder;
            }
            issue.missing.push_back(std::move(m));
        }
        if (!issue.missing.empty()) out.push_back(std::move(issue));
    }
    return out;
}

// ------------------------------------------------------------------------------------------------------------------ JSON

Json requirement_cache_to_json(const std::map<int64_t, ModRequirementInfo>& m) {
    Json mods = Json::object_();
    for (const auto& [id, i] : m) {
        Json j = Json::object_();
        j.set("name", i.name);
        j.set("t", i.fetched_at);
        j.set("official_checked", i.official_checked);
        j.set("removed", i.removed);
        j.set("page_checked", i.page_checked);
        Json off = Json::array_();
        for (const OfficialRequirement& r : i.official) {
            Json o = Json::object_();
            o.set("mod", r.mod_id);
            o.set("game", r.game_id);
            o.set("name", r.name);
            o.set("url", r.url);
            o.set("notes", r.notes);
            o.set("external", r.external);
            off.push(std::move(o));
        }
        j.set("official", std::move(off));
        Json page = Json::array_();
        for (int64_t p : i.page_mentions) page.push(Json::integer_(p));
        j.set("page", std::move(page));
        mods.set(std::to_string(id), std::move(j));
    }
    Json out = Json::object_();
    out.set("schema", 1);
    out.set("mods", std::move(mods));
    return out;
}

std::map<int64_t, ModRequirementInfo> requirement_cache_from_json(const Json& j) {
    std::map<int64_t, ModRequirementInfo> out;
    const Json* mods = j.get("mods");
    if (!mods || !mods->is_object()) return out;
    for (const auto& [key, v] : mods->object) {
        ModRequirementInfo i;
        i.mod_id = std::atoll(key.c_str());
        if (i.mod_id <= 0 || !v.is_object()) continue;
        i.name = v.str("name");
        i.fetched_at = v.int_or("t");
        i.official_checked = v.bool_or("official_checked");
        i.removed = v.bool_or("removed");
        i.page_checked = v.bool_or("page_checked");
        if (const Json* off = v.get("official"); off && off->is_array())
            for (const Json& o : off->array) i.official.push_back({o.int_or("mod"), o.int_or("game"), o.str("name"), o.str("url"), o.str("notes"), o.bool_or("external")});
        if (const Json* page = v.get("page"); page && page->is_array())
            for (const Json& p : page->array) i.page_mentions.push_back(p.integer);
        out[i.mod_id] = std::move(i);
    }
    return out;
}

Json to_json(const PlanEntry& e) {
    Json j = Json::object_();
    j.set("mod_id", e.mod_id);
    j.set("name", e.name);
    j.set("action", to_string(e.action));
    j.set("source", to_string(e.source));
    j.set("main", e.is_main);
    j.set("likely_covered", e.likely_covered);
    j.set("skipped_by_player", e.skipped_by_player);
    j.set("covered_pt", e.covered_pt);
    j.set("covered_en", e.covered_en);
    j.set("covered_part", e.covered_part);
    j.set("by_manager", e.by_manager);
    j.set("url", e.url);
    j.set("notes", e.notes);
    j.set("folder", e.folder);
    j.set("size_bytes", e.size_bytes);
    Json by = Json::array_(), needs = Json::array_();
    for (int64_t v : e.needed_by) by.push(Json::integer_(v));
    for (int64_t v : e.needs) needs.push(Json::integer_(v));
    j.set("needed_by", std::move(by));
    j.set("needs", std::move(needs));
    return j;
}

Json to_json(const RequirementPlan& p) {
    Json j = Json::object_();
    Json steps = Json::array_(), others = Json::array_();
    for (const auto& e : p.steps) steps.push(to_json(e));
    for (const auto& e : p.others) others.push(to_json(e));
    j.set("steps", std::move(steps));
    j.set("others", std::move(others));
    j.set("complete", p.complete);
    j.set("cycle", p.cycle);
    return j;
}

Json to_json(const std::vector<InstalledIssue>& v) {
    Json a = Json::array_();
    for (const auto& i : v) {
        Json j = Json::object_();
        j.set("folder", i.folder);
        j.set("mod_id", i.mod_id);
        j.set("enabled", i.enabled);
        Json miss = Json::array_();
        for (const auto& m : i.missing) {
            Json o = Json::object_();
            o.set("mod_id", m.mod_id);
            o.set("name", m.name);
            o.set("source", to_string(m.source));
            o.set("installed_but_off", m.installed_but_off);
            o.set("likely_covered", m.likely_covered);
            o.set("folder", m.folder);
            miss.push(std::move(o));
        }
        j.set("missing", std::move(miss));
        a.push(std::move(j));
    }
    Json out = Json::object_();
    out.set("mods", std::move(a));
    return out;
}

// --------------------------------------------------------------------------------------------------------------- GraphQL

Result<std::string> NexusClient::graphql(const std::string& query) {
    Json body = Json::object_();
    body.set("query", query);
    Call c;
    c.url = o_.v2_url;
    c.method = "POST";
    c.body = body.dump();
    c.ttl = 0;   // the caller keeps its own copy, and only of a good answer
    auto r = call(c);
    if (!r.ok()) return r.error();
    if (r->status != 200) return make_error(ErrorCode::HttpStatus, "nexus", "Nexus answered with error " + std::to_string(r->status) + ".", "Try again later.");
    return r->body;
}

}  // namespace desmm
