// SPDX-License-Identifier: MIT
// The Item Randomizer's screens: the options, the "ready" dialog, the spoiler list and the mod's side panel.
#pragma once

#include <string>

#include "ui/app_state.hpp"
#include "ui/loc.hpp"

namespace desmm::ui {

std::string random_modal_html(const AppState& s, const Localizer& loc);
std::string random_side_html(const AppState& s, const Localizer& loc, const ModRow& m);
/// The extra sentence of the uninstall question for a randomizer that moved keys ("" otherwise).
std::string random_remove_warning(const AppState& s, const Localizer& loc, const std::string& mod);
/// True when this mod is a randomizer that moved keys: switching it mid-game can put a key out of reach.
bool random_moves_keys(const ModRow& m);

}  // namespace desmm::ui
