// SPDX-License-Identifier: MIT
#include "desmm/incompatible.hpp"

#include <unordered_map>

namespace desmm {

namespace {

std::string plain(const std::string& s) {
    std::string o;
    for (unsigned char c : fold_text(s))
        if (c >= 0x80 || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z')) o += char(c);
    return o;
}

/// The names of one side of a rule, made comparable once.
struct Names {
    std::vector<std::pair<std::string, bool>> want;   // the plain name, and "only how it starts" (a name that ends in *)
    explicit Names(const std::vector<std::string>& names) {
        for (const std::string& n : names)
            if (std::string p = plain(n); !p.empty()) want.emplace_back(std::move(p), n.back() == '*');
    }
    bool match(const std::pair<std::string, std::string>& mod) const {   // folder, catalog id
        for (const auto& [name, start] : want)
            if (start ? mod.first.compare(0, name.size(), name) == 0 : mod.first == name || mod.second == name) return true;
        return false;
    }
};

constexpr size_t kMaxRules = 5000;   // a list from elsewhere may be long: this much of it is looked at

}  // namespace

std::vector<IncompatibleRule> catalog_incompatible(const CatalogData& catalog) {
    std::vector<IncompatibleRule> out;
    std::unordered_map<std::string, const CatalogEntry*> by_id;
    for (const CatalogEntry& e : catalog.entries) by_id.emplace(e.id, &e);
    auto add = [&](const CatalogEntry& e, const std::string& id, bool inside) {
        if (out.size() >= kMaxRules) return;
        IncompatibleRule r;
        r.a = {e.id, e.folder_name()};
        r.b = {id};
        const auto at = by_id.find(id);
        const CatalogEntry* other = at == by_id.end() ? nullptr : at->second;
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
    std::vector<std::pair<std::string, std::string>> names;
    for (const InstalledMod& m : mods) names.emplace_back(plain(m.name), plain(m.catalog));
    for (const IncompatibleRule& r : rules) {
        const Names a(r.a), b(r.b);
        for (size_t i = 0; i < mods.size(); ++i) {
            if (!a.match(names[i])) continue;
            for (size_t j = 0; j < mods.size(); ++j) {
                if (i == j || !b.match(names[j])) continue;
                const size_t x = i < j ? i : j, y = i < j ? j : i;
                bool known = false;
                for (const IncompatiblePair& p : out) known = known || (p.first == x && p.second == y);
                const int above = r.above == 0 ? 0 : (r.above == 1 ? i : j) == x ? 1 : 2;
                if (!known) out.push_back({x, y, r.why_pt, r.why_en, above});
            }
        }
    }
    return out;
}

}  // namespace desmm
