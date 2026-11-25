// SPDX-License-Identifier: MIT
// The Explore and Collections screens and their modals, as RML built from AppState (no RmlUi types here).
#pragma once

#include <string>
#include <vector>

#include "ui/app_state.hpp"
#include "ui/loc.hpp"

namespace desmm::ui {

/// The two-language texts of the catalog travel as "pt-BR text<TAB>English text"; this picks one for `lang`.
std::string pick_text(const std::string& both, const std::string& lang);
/// 5400 -> "5.400" (pt-BR) / "5,400" (English).
std::string format_count(uint64_t n, const std::string& lang);

const CatalogRow* find_catalog_row(const ExploreState& ex, const std::string& id);
CatalogRow* find_nexus_row(ExploreState& ex, const std::string& id);
/// The file the player has picked for a Nexus mod (else the author's main file; never one that cannot be opened when another can).
const CatalogVariantRow* selected_variant(const ExploreState& ex, const CatalogRow& r);
/// The share code as the Collections tab shows it: about half of it and an ellipsis.
std::string share_code_preview(const std::string& code);
/// The catalog entries that pass the search, category and source filters, in the chosen order.
std::vector<const CatalogRow*> visible_catalog_rows(const AppState& s);
/// The library row an entry is installed as (by catalog id, else by folder name), or null.
const ModRow* installed_row_of(const AppState& s, const CatalogRow& row);

/// Everything below the tabs on the Explore tab.
std::string explore_html(const AppState& s, const Localizer& loc);
/// Only the cards (the part that changes while typing in the search box).
std::string explore_grid_html(const AppState& s, const Localizer& loc);
std::string collections_html(const AppState& s, const Localizer& loc);
/// The modal for one of the catalog's ModalKinds; "" for any other.
std::string catalog_modal_html(const AppState& s, const Localizer& loc);

}  // namespace desmm::ui
