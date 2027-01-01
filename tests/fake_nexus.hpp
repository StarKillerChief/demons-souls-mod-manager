// SPDX-License-Identifier: MIT
// A fake Nexus answering every request of the manager, and a manager rig over it with a fake Downloads folder. No network,
// no browser. Shared by the requirement and the Nexus window tests; include inside one test file at a time.
#pragma once

#include <cstdlib>
#include <set>

#include "desmm/requirement_queue.hpp"
#include "helpers.hpp"

using namespace desmm;
using th::Env;

namespace {

// ------------------------------------------------------------------------------------------------------------ fake Nexus

struct FakeMod {
    std::string name;
    std::vector<int64_t> needs;        // the official list
    std::string description;           // JSON-safe text
};

class FakeNexus final : public IHttpClient {
public:
    std::map<int64_t, FakeMod> mods;
    std::set<int64_t> refuse;          // mods whose files Nexus only gives from the page (403 without a key)
    std::set<int64_t> broken;          // the CDN answers 500
    bool offline = false, premium = false;
    int graphql = 0, downloads = 0, requests = 0;
    std::vector<int64_t> link_asks;    // the order download links were asked for

    std::set<int64_t> two_files;       // mods that also have an optional file
    std::set<int64_t> variants;        // their archive holds two versions to choose from
    std::set<int64_t> programs;        // their file is a program: sound, and never a mod for here
    std::set<int64_t> bad;             // their file is not an archive: it downloads fine and cannot be installed
    std::set<int64_t> newer;           // a newer main file replaces the old one (file id mod * 10 + 5)
    std::string account = "SecretPlayerName";
    // file ids are mod * 10 (main) and mod * 10 + 1 (optional)
    std::string zip_of_file(int64_t f) const {
        if (bad.count(f / 10)) {   // the right size, so it is accepted as the file, and no archive
            const std::string good = th::build_zip({th::file("param/file" + std::to_string(f) + "/data.param", "content of " + std::to_string(f) + std::string(size_t(150 + f % 100), 'x'))});
            return std::string(good.size(), '?');
        }
        if (programs.count(f / 10)) return th::build_zip({th::file("Randomizer/Randomizer.exe", "MZ program"), th::file("Randomizer/readme.txt", "Run it.")});
        if (variants.count(f / 10))
            return th::build_zip({th::file("Option A/menu/a" + std::to_string(f) + ".tpf", "A"), th::file("Option A/menu/common.tpf", "common"),
                                  th::file("Option B/menu/b" + std::to_string(f) + ".tpf", "B"), th::file("Option B/menu/common.tpf", "common")});
        return th::build_zip({th::file("param/file" + std::to_string(f) + "/data.param", "content of " + std::to_string(f) + std::string(size_t(150 + f % 100), 'x'))});
    }
    std::string zip_of(int64_t mod) const { return zip_of_file(mod * 10); }
    std::string file_name(int64_t mod) const { return "Mod " + std::to_string(mod) + "-" + std::to_string(mod) + "-1-0-1700000000.zip"; }
    std::string extra_name(int64_t mod) const { return "Mod " + std::to_string(mod) + " extra-" + std::to_string(mod) + "-1-0-1700000001.zip"; }

    Status get(const HttpRequest& rq, const HttpCallbacks& cb) override {
        ++requests;
        if (offline) return make_error(ErrorCode::NetworkError, rq.url, "offline (simulated)", "");
        const std::string& u = rq.url;
        auto number_after = [](const std::string& s, const std::string& tag, size_t from = 0) {
            const size_t at = s.find(tag, from);
            return at == std::string::npos ? int64_t(0) : int64_t(std::atoll(s.c_str() + at + tag.size()));
        };
        if (u == "https://api.nexusmods.com/v2/graphql") {
            ++graphql;
            std::string nodes;
            for (size_t at = rq.body.find("modId:"); at != std::string::npos; at = rq.body.find("modId:", at + 1)) {
                const int64_t id = std::atoll(rq.body.c_str() + at + 6);
                auto m = mods.find(id);
                if (m == mods.end()) continue;
                std::string reqs;
                for (int64_t n : m->second.needs)
                    reqs += std::string(reqs.empty() ? "" : ",") + R"({"modId":")" + std::to_string(n) + R"(","modName":"Mod )" + std::to_string(n) + R"(","gameId":"2952","url":"","notes":"","externalRequirement":false})";
                nodes += std::string(nodes.empty() ? "" : ",") + R"({"modId":)" + std::to_string(id) + R"(,"name":")" + m->second.name + R"(","status":"published","modRequirements":{"nexusRequirements":{"nodes":[)" + reqs + "]}}}";
            }
            return answer(cb, 200, R"({"data":{"legacyMods":{"nodes":[)" + nodes + "]}}}");
        }
        if (u.find("/users/validate.json") != std::string::npos)   // the real answer carries the key and the mail address too
            return answer(cb, 200, R"({"user_id":7,"key":"TESTKEY-0123456789-abcdefghijklmnop","name":")" + account +
                                       R"(","email":"secret.mail@example.test","is_premium":)" + (premium ? "true" : "false") + R"(,"is_supporter":false})");
        if (u.find("/v3/mods/search") != std::string::npos) {
            std::string list;
            for (const auto& [id, m] : mods)
                list += std::string(list.empty() ? "" : ",") + R"({"game_scoped_id":")" + std::to_string(id) + R"(","name":")" + m.name + R"(","author":{"name":"Someone"}})";
            return answer(cb, 200, R"({"data":{"mods":[)" + list + "]}}");
        }
        if (u.find("/v3/games/demonssouls/mods/") != std::string::npos) {
            const int64_t id = number_after(u, "/mods/");
            auto m = mods.find(id);
            if (m == mods.end()) return answer(cb, 404, "{}");
            return answer(cb, 200, R"({"data":{"game_scoped_id":")" + std::to_string(id) + R"(","name":")" + m->second.name + R"(","description":")" + m->second.description + R"("}})");
        }
        if (u.find("/files.json") != std::string::npos) {
            const int64_t id = number_after(u, "/mods/");
            if (!mods.count(id)) return answer(cb, 404, "{}");
            const bool update = newer.count(id) > 0;
            const int64_t main = id * 10 + (update ? 5 : 0);
            const std::string updates = update ? R"({"old_file_id":)" + std::to_string(id * 10) + R"(,"new_file_id":)" + std::to_string(main) + "}" : "";
            return answer(cb, 200, R"({"files":[{"file_id":)" + std::to_string(main) + R"(,"name":"Main file","version":")" + (update ? "2.0" : "1.0") +
                                       R"(","category_name":"MAIN","is_primary":true,"file_name":")" + file_name(id) + R"(","size_in_bytes":)" + std::to_string(zip_of_file(main).size()) + "}" +
                                       extra_json(id) + R"(],"file_updates":[)" + updates + "]}");
        }
        if (u.find("/download_link.json") != std::string::npos) {
            const int64_t id = number_after(u, "/mods/");
            link_asks.push_back(id);
            const int64_t f = number_after(u, "/files/");
            if (!premium && refuse.count(id) && u.find("?key=") == std::string::npos) return answer(cb, 403, "{}");
            return answer(cb, 200, R"([{"name":"CDN","short_name":"CDN","URI":"https://cf-files.nexusmods.com/cdn/)" + std::to_string(f) + R"(.zip"}])");
        }
        if (u.find("cf-files.nexusmods.com/cdn/") != std::string::npos) {
            const int64_t f = number_after(u, "/cdn/");
            ++downloads;
            if (broken.count(f / 10)) return answer(cb, 500, "no");
            return answer(cb, 200, zip_of_file(f));
        }
        return answer(cb, 404, "{}");
    }

private:
    std::string extra_json(int64_t id) const {
        if (!two_files.count(id)) return {};
        return R"(,{"file_id":)" + std::to_string(id * 10 + 1) + R"(,"name":"Extra","version":"1.0","category_name":"OPTIONAL","is_primary":false,"file_name":")" + extra_name(id) +
               R"(","size_in_bytes":)" + std::to_string(zip_of_file(id * 10 + 1).size()) + "}";
    }
    static Status answer(const HttpCallbacks& cb, int status, const std::string& body) {
        HttpHead h;
        h.status = status;
        h.content_length = h.total_length = body.size();
        if (cb.on_head && !cb.on_head(h)) return ok_status();
        if (cb.on_data && !body.empty()) cb.on_data(body.data(), body.size());
        return ok_status();
    }
};

// A manager with a signed-in key over the fake, a fake Downloads folder and a recorder for the browser.
struct Rig {
    Env env;
    FakeNexus net;
    MemoryKeyStore keys;
    std::unique_ptr<Manager> m;
    std::vector<std::string> opened;
    bool browser_works = true;
    fs::path downloads() const { return env.root / "Downloads"; }

    Rig() {
        keys.save("TESTKEY-0123456789-abcdefghijklmnop");
        fs::create_directories(downloads());
        m = open();
    }
    std::unique_ptr<Manager> open() {
        ManagerOptions o = env.options();
        o.http = &net;
        o.nexus_keys = &keys;
        o.nexus_sleep = [](int) {};
        o.download_attempts = 1;
        auto r = Manager::open(std::move(o));
        CHECK_OK(r);
        return std::move(r.value());
    }
    std::unique_ptr<RequirementQueue> queue() {
        QueueOptions o;
        o.downloads_dir = downloads();
        o.open_page = [this](const std::string& url) {
            opened.push_back(url);
            return browser_works;
        };
        return std::make_unique<RequirementQueue>(*m, o);
    }
    void mod(int64_t id, std::vector<int64_t> needs = {}) { net.mods[id] = {"Mod " + std::to_string(id), std::move(needs), ""}; }
    // chain 101 -> 102 -> 103
    void chain() {
        mod(101, {102});
        mod(102, {103});
        mod(103);
    }
    RequirementPlan plan(int64_t id) {
        auto p = m->plan_requirements({id});
        CHECK_OK(p);
        return p.value();
    }
    /// As a browser leaves it: the file, and Windows' note of where it came from.
    void arrive(int64_t id, const std::string& name = {}) {
        fs::path file = downloads() / path_from_utf8(name.empty() ? net.file_name(id) : name);
        th::write_file(file, net.zip_of(id));
        file += ":Zone.Identifier";
        th::write_file(file, "[ZoneTransfer]\r\nZoneId=3\r\nHostUrl=https://cf-files.nexusmods.com/cdn/2952/a.zip?md5=x\r\n");
    }
    std::vector<std::string> order() {
        std::vector<std::string> out;
        auto o = m->order();
        CHECK_OK(o);
        for (const auto& e : o->effective) out.push_back(e.name + (e.on ? "" : " (off)"));
        return out;
    }
    size_t restore_points() { return m->restore_points()->size(); }
};

}  // namespace
