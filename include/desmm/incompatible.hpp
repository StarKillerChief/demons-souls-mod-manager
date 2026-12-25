// SPDX-License-Identifier: MIT
// Mods that get in each other's way when both are on, although no file check can tell: one already has the other inside, or both do the same
// job. Pairs come from the "contains" and "conflicts" fields of the catalogue entries. This is a question for the player, never a block.
#pragma once

#include <string>
#include <vector>

#include "desmm/catalog.hpp"

namespace desmm {

struct IncompatibleRule {
    std::vector<std::string> a, b;   // catalogue ids and folder names; compared without case, spaces and signs; "name*" = starts with
    std::string why_pt, why_en;      // one sentence ("" = nothing more to say)
    int above = 0;                   // with both on, which side has to be higher in the order: 1 = a, 2 = b (0 = not known)
};

struct InstalledMod {
    std::string name;      // the folder
    std::string catalog;   // the catalogue entry it came from ("" = none)
};

struct IncompatiblePair {
    size_t first = 0, second = 0;    // indexes into the list given
    std::string why_pt, why_en;
    int above = 0;                   // which of the two has to be higher in the order: 1 = first, 2 = second (0 = not known)
};

/// One rule for every id an entry names in "conflicts" or "contains"; the other side may or may not be in the catalogue.
std::vector<IncompatibleRule> catalog_incompatible(const CatalogData& catalog);
/// Every pair of the list that some rule names, each once.
std::vector<IncompatiblePair> find_incompatible(const std::vector<InstalledMod>& mods, const std::vector<IncompatibleRule>& rules);

}  // namespace desmm
