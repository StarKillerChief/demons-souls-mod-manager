// SPDX-License-Identifier: MIT
#include "desmm/incompatible.hpp"

namespace desmm {

namespace {

std::string plain(const std::string& s) {
    std::string o;
    for (unsigned char c : fold_text(s))
        if (c >= 0x80 || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z')) o += char(c);
    return o;
}

bool matches(const InstalledMod& m, const std::vector<std::string>& names) {
    const std::string folder = plain(m.name), id = plain(m.catalog);
    for (const std::string& n : names) {
        const std::string want = plain(n);
        if (want.empty()) continue;
        if (!n.empty() && n.back() == '*') {
            if (folder.compare(0, want.size(), want) == 0) return true;
        } else if (folder == want || id == want) return true;
    }
    return false;
}

}  // namespace

std::vector<IncompatibleRule> catalog_incompatible(const CatalogData& catalog) {
    std::vector<IncompatibleRule> out;
    auto add = [&](const CatalogEntry& e, const std::string& id, bool inside) {
        IncompatibleRule r;
        r.a = {e.id, e.folder_name()};
        r.b = {id};
        const CatalogEntry* other = catalog.find(id);
        if (other) r.b.push_back(other->folder_name());
        if (inside) {
            r.above = 1;
            r.why_pt = "\"" + e.name + "\" j\xC3\xA1 traz \"" + (other ? other->name : id) + "\" dentro dele.";
            r.why_en = "\"" + e.name + "\" already has \"" + (other ? other->name : id) + "\" inside.";
        }
        out.push_back(std::move(r));
    };
    for (const CatalogEntry& e : catalog.entries) {   // "contains" first: a pair named both ways keeps its reason
        for (const std::string& id : e.contains) add(e, id, true);
        for (const std::string& id : e.conflicts) add(e, id, false);
    }
    return out;
}

std::vector<IncompatiblePair> find_incompatible(const std::vector<InstalledMod>& mods, const std::vector<IncompatibleRule>& rules) {
    std::vector<IncompatiblePair> out;
    for (const IncompatibleRule& r : rules)
        for (size_t i = 0; i < mods.size(); ++i) {
            if (!matches(mods[i], r.a)) continue;
            for (size_t j = 0; j < mods.size(); ++j) {
                if (i == j || !matches(mods[j], r.b)) continue;
                const size_t x = i < j ? i : j, y = i < j ? j : i;
                bool known = false;
                for (const IncompatiblePair& p : out) known = known || (p.first == x && p.second == y);
                const int above = r.above == 0 ? 0 : (r.above == 1 ? i : j) == x ? 1 : 2;
                if (!known) out.push_back({x, y, r.why_pt, r.why_en, above});
            }
        }
    return out;
}

}  // namespace desmm
