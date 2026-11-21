// SPDX-License-Identifier: MIT
#include "desmm/conflicts.hpp"

#include <algorithm>
#include <map>

#include "desmm/util.hpp"

namespace desmm {

ConflictIndex build_conflicts(const std::vector<ModInfo>& mods, bool only_enabled) {
    ConflictIndex out;
    std::map<std::string, std::vector<size_t>> owners;   // lower path -> indexes into `taking` (in load order)
    std::vector<const ModInfo*> taking;
    for (const ModInfo& m : mods) {
        if (!m.usable() || m.root.empty()) continue;
        if (only_enabled && !m.enabled) continue;
        taking.push_back(&m);
        out.mods.push_back({m.name, 0, {}, {}});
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
        out.mods[idxs.front()].wins.push_back(path);
        for (size_t k = 1; k < idxs.size(); ++k) out.mods[idxs[k]].loses.push_back({path, fc.winner});
        out.files.push_back(std::move(fc));
    }
    return out;
}

}  // namespace desmm
