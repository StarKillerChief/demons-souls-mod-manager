// SPDX-License-Identifier: MIT
// The manager's own small gameplay mods (docs/compatibility.md section 14): each is a short list of values changed in the
// player's own parameter files, built on this PC. No file, text or picture of another mod is used; where a mod gave the idea
// it is credited. Every value is one the game's own tables show (row numbers and field names of the game's definitions).
#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "desmm/error.hpp"
#include "desmm/progress.hpp"

namespace desmm {

struct Recipe {
    std::string id;           // "old_monk_drop"
    std::string name;         // the mod folder's name
    std::string name_pt;
    std::string summary;      // one sentence, English
    std::string summary_pt;
    std::string credit;       // whose idea it is ("" = none)
    int credit_mod = 0;       // its Nexus number (0 = none)
};

const std::vector<Recipe>& recipes();
const Recipe* find_recipe(const std::string& id);

struct RecipeResult {
    size_t files = 0;    // parameter archives written
    size_t values = 0;   // values changed in the first of them
};

/// Builds the mod's files into `out` (created) from the player's game, which is only read. ConvertMismatch when the game's
/// tables are not the ones the recipe was written for: nothing is left in `out`.
Result<RecipeResult> build_recipe(const std::string& id, const std::filesystem::path& game_usrdir, const std::filesystem::path& out, const OpContext& ctx = {});

}  // namespace desmm
