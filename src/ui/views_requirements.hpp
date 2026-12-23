// SPDX-License-Identifier: MIT
// What a mod needs and what Soulbrandt already does: the dialog before installing, the download queue's two dialogs, the
// badge and boxes in Explore and the Library's "a mod is missing". Mockups approved on 2026-12-23; see docs/requirements.md.
#pragma once

#include <optional>
#include <string>

#include "desmm/requirements.hpp"
#include "ui/app_state.hpp"
#include "ui/loc.hpp"

namespace desmm::ui {

/// The mod's number on Nexus, from the row itself or its "nexus-<number>" id; 0 when it has none.
int64_t nexus_number(const CatalogRow& r);
/// What Soulbrandt (the installed version) already does of this mod.
std::optional<desmm::SoulbrandtCovers> covered_by_soulbrandt(const AppState& s, const CatalogRow& r);
/// Soulbrandt does all of it, checked: the card says so and the button is "install anyway".
bool fully_covered(const AppState& s, const CatalogRow& r);
std::string covered_box_html(const AppState& s, const Localizer& loc, const CatalogRow& r);
/// The side panel's "Needs" list ("" when there is nothing to say).
std::string needs_block_html(const AppState& s, const Localizer& loc, const CatalogRow& r);
/// The Library's panel: the warning, the "install what is missing" button and the list ("" when nothing is missing).
std::string missing_block_html(const Localizer& loc, const ModRow& m);
/// Is a question needed before installing (another mod to fetch, or one that cannot be had)?
bool plan_needs_question(const ReqPlanUi& p);
/// ModalKind::Needs, CollectionNeeds, Requirements (a catalog entry), Queue and QueueManual.
std::string requirement_modal_html(const AppState& s, const Localizer& loc);

}  // namespace desmm::ui
