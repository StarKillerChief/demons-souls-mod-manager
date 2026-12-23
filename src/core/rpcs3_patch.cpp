// SPDX-License-Identifier: MIT
#include "desmm/rpcs3_patch.hpp"

#include <cstdint>
#include <cstdlib>
#include <map>
#include <set>

#include "desmm/util.hpp"

namespace desmm {
namespace {

constexpr size_t kMaxWrites = 20000, kMaxPatches = 200;
constexpr int64_t kFar = 0x10000;   // no function of this program is this long: a branch that far into the patch's own writes is into a cave

struct Write {
    std::string type;
    uint32_t addr = 0, value = 0;
};

std::string trim(std::string s) {
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t')) ++a;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r')) --b;
    return s.substr(a, b - a);
}

std::string unquote(std::string s) {
    s = trim(std::move(s));
    if (s.size() >= 2 && (s.front() == '"' || s.front() == '\'') && s.back() == s.front()) return s.substr(1, s.size() - 2);
    return s;
}

// "- [ be32, 0x0030ec00, 0x4bf10a88 ] # ..." -> the three parts
bool item(const std::string& line, std::vector<std::string>& parts) {
    const size_t a = line.find('['), b = line.find(']');
    if (line.empty() || line[0] != '-' || a == std::string::npos || b == std::string::npos || b < a) return false;
    parts.clear();
    size_t at = a + 1;
    while (at <= b) {
        size_t comma = line.find(',', at);
        if (comma == std::string::npos || comma > b) comma = b;
        parts.push_back(unquote(line.substr(at, comma - at)));
        at = comma + 1;
    }
    return parts.size() >= 2;
}

bool is_cave_type(const std::string& t) { return t == "alloc" || t == "calloc" || t == "jump" || t == "jumpl" || t == "jumpf"; }

// the target of a PowerPC b / bl / bc written at `addr`; false for other instructions and for absolute branches
bool branch_target(const Write& w, int64_t& target) {
    if (w.type != "be32") return false;
    const uint32_t op = w.value >> 26;
    if (op == 18 && !(w.value & 2)) {
        int64_t d = w.value & 0x03FFFFFC;
        if (d & 0x02000000) d -= 0x04000000;
        target = int64_t(w.addr) + d;
        return true;
    }
    return false;
}

}  // namespace

std::vector<PatchSummary> summarize_rpcs3_patch(std::string_view text, const std::string& title_id) {
    std::map<std::string, std::vector<Write>> anchors;
    struct Patch {
        std::string name;
        bool ours = false;
        std::vector<Write> writes;
    };
    std::vector<Patch> patches;
    std::string section, anchor;   // section: "anchors" | "ppu" | ""
    bool in_patch = false, in_games = false;
    size_t total = 0;
    size_t at = 0;
    while (at <= text.size() && total < kMaxWrites) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string raw(text.substr(at, nl - at));
        at = nl + 1;
        const size_t indent = raw.find_first_not_of(' ');
        const std::string line = trim(raw);
        if (indent == std::string::npos || line.empty() || line[0] == '#') continue;
        if (indent == 0 && line[0] != '-') {
            section = line.rfind("Anchors:", 0) == 0 ? "anchors" : line.rfind("PPU-", 0) == 0 ? "ppu" : "";
            anchor.clear();
            in_patch = in_games = false;
            continue;
        }
        std::vector<std::string> parts;
        if (section == "anchors") {
            if (const size_t amp = line.find('&'); amp != std::string::npos && line[0] != '-') {
                anchor = trim(line.substr(amp + 1));
                anchor = anchor.substr(0, anchor.find_first_of(" \t#"));
            } else if (!anchor.empty() && item(line, parts) && parts.size() >= 3) {
                anchors[anchor].push_back({parts[0], uint32_t(std::strtoul(parts[1].c_str(), nullptr, 0)), uint32_t(std::strtoul(parts[2].c_str(), nullptr, 0))});
                ++total;
            }
        } else if (section == "ppu") {
            if (indent == 2 && line.back() == ':') {
                if (patches.size() >= kMaxPatches) break;
                patches.push_back({unquote(line.substr(0, line.size() - 1)), false, {}});
                in_patch = in_games = false;
            } else if (patches.empty()) {
                continue;
            } else if (indent == 4) {
                in_patch = line.rfind("Patch:", 0) == 0;
                in_games = line.rfind("Games:", 0) == 0;
            } else if (in_games) {
                if (line.rfind(title_id + ":", 0) == 0 || line.rfind("All:", 0) == 0) patches.back().ours = true;
            } else if (in_patch && item(line, parts)) {
                if (parts[0] == "load" && !parts[1].empty() && parts[1][0] == '*') {
                    const auto& from = anchors[parts[1].substr(1)];
                    patches.back().writes.insert(patches.back().writes.end(), from.begin(), from.end());
                    total += from.size();
                } else {
                    patches.back().writes.push_back(
                        {parts[0], uint32_t(std::strtoul(parts[1].c_str(), nullptr, 0)), parts.size() > 2 ? uint32_t(std::strtoul(parts[2].c_str(), nullptr, 0)) : 0u});
                    ++total;
                }
            }
        }
    }
    std::vector<PatchSummary> out;
    for (const Patch& p : patches) {
        PatchSummary s{p.name, p.ours, false, p.writes.size()};
        std::set<int64_t> written;
        for (const Write& w : p.writes) written.insert(w.addr);
        for (const Write& w : p.writes) {
            int64_t target = 0;
            if (is_cave_type(w.type)) s.cave = true;
            else if (branch_target(w, target) && written.count(target) && std::llabs(target - int64_t(w.addr)) > kFar) s.cave = true;
        }
        out.push_back(std::move(s));
    }
    return out;
}

}  // namespace desmm
