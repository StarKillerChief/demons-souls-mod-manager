// SPDX-License-Identifier: MIT
#include "desmm/conflicts.hpp"

#include <algorithm>
#include <map>

#include "desmm/util.hpp"

namespace desmm {

namespace {
bool ends(const std::string& s, const char* t) {
    const std::string x(t);
    return s.size() >= x.size() && s.compare(s.size() - x.size(), x.size(), x) == 0;
}
// docs/143 4d: param files (param/.../*.parambnd, *.parambnd.dcx, *.param) and text archives (msg/.../*.msgbnd[.dcx]).
bool merged_by_the_game(const std::string& low) {
    if (low.rfind("param/", 0) == 0) return ends(low, ".parambnd") || ends(low, ".parambnd.dcx") || ends(low, ".param");
    if (low.rfind("msg/", 0) == 0) return ends(low, ".msgbnd") || ends(low, ".msgbnd.dcx");
    return false;
}
}  // namespace

ConflictIndex build_conflicts(const std::vector<ModInfo>& mods, bool only_enabled) {
    ConflictIndex out;
    std::map<std::string, std::vector<size_t>> owners;   // lower path -> indexes into `taking` (in load order)
    std::vector<const ModInfo*> taking;
    for (const ModInfo& m : mods) {
        if (!m.usable() || m.root.empty()) continue;
        if (only_enabled && !m.enabled) continue;
        taking.push_back(&m);
        out.mods.push_back({m.name, 0, 0, {}, {}});
        const size_t idx = taking.size() - 1;
        std::string last;
        for (const ModFile& f : m.file_list) {
            if (f.rel.find('/') == std::string::npos) continue;   // beside the game's folders: nothing the game looks up by path
            const std::string low = ascii_lower(f.rel);
            auto& v = owners[low];
            if (v.empty() || v.back() != idx) v.push_back(idx);   // a mod lists a path once
            ++out.mods[idx].provided;
        }
    }
    for (const auto& [path, idxs] : owners) {
        if (idxs.size() < 2) continue;
        FileConflict fc;
        fc.path = path;
        for (size_t i : idxs) fc.providers.push_back(taking[i]->name);
        fc.winner = fc.providers.front();
        // the manager's combined mod above the others: it has both mods' changes, so nobody loses the file
        if (merged_by_the_game(path) || taking[idxs.front()]->has_feature("desmm_merge")) {
            fc.merged = true;
            for (size_t i : idxs) ++out.mods[i].merged;
            out.files.push_back(std::move(fc));
            continue;
        }
        out.mods[idxs.front()].wins.push_back(path);
        for (size_t k = 1; k < idxs.size(); ++k) out.mods[idxs[k]].loses.push_back({path, fc.winner});
        out.files.push_back(std::move(fc));
    }
    return out;
}

}  // namespace desmm
