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
/// The same row in any of the three lists, to fill in what arrives later (its picture, its page). What a row IS comes
/// from the row itself (CatalogRow::from_nexus), never from being found here.
CatalogRow* find_row(ExploreState& ex, const std::string& id);
/// How "Install" installs this row: the Nexus page's own files, or the catalog's entry (which knows its source itself).
enum class InstallRoute { Catalog, NexusPage };
InstallRoute install_route(const CatalogRow& r);
/// "Install" has to ask for the Nexus sign-in first: only for a mod whose files are on Nexus.
/// The entry of our list (GitHub, no account needed) that is the same mod as this Nexus page; null = the mod is only on Nexus.
const CatalogRow* github_twin(const ExploreState& ex, const CatalogRow& r);
bool install_needs_sign_in(const CatalogRow& r, bool signed_in);
/// The file the player has picked for a Nexus mod (else the author's main file; never one that cannot be opened when another can).
const CatalogVariantRow* selected_variant(const ExploreState& ex, const CatalogRow& r);
/// The share code as the Collections tab shows it: the whole code (wrapped into lines inside its box).
/// The catalog entries that pass the search, category and source filters, in the chosen order.
std::vector<const CatalogRow*> visible_catalog_rows(const AppState& s);
/// "ps3" | "maybe" | "ps5": a provisional guess from the page's words (the Nexus page has no platform field); non-Nexus rows are "ps3".
std::string platform_of(const CatalogRow& r);
/// "2026-12-12T10:00:00Z" -> "12/12/2026" (pt-BR) / "2026-12-12"; "" when the text is not a date.
std::string format_date(const std::string& iso, const std::string& lang);
/// The same from a unix time (UTC).
std::string format_date_unix(int64_t unix_time, const std::string& lang);
/// The library folder a Nexus file was installed as, or null.
const ModRow* installed_file_row(const AppState& s, const CatalogRow& row, const CatalogVariantRow& v);
/// How many folders of this entry are installed (one per file).
size_t installed_files(const AppState& s, const CatalogRow& row);
/// The library row an entry is installed as (by catalog id, else by folder name), or null.
const ModRow* installed_row_of(const AppState& s, const CatalogRow& row);

/// The Explore panel of one catalog entry, for the Library's "Mod page" tab ("" is never returned: while the page is still being
/// fetched it says so). `catalog_id` is the ModRow's `catalog`.
std::string catalog_page_html(const AppState& s, const Localizer& loc, const std::string& catalog_id);
/// Everything below the tabs on the Explore tab.
std::string explore_html(const AppState& s, const Localizer& loc);
/// Only the cards (the part that changes while typing in the search box).
bool is_favorite(const ExploreState& ex, const std::string& id);
/// The bookmark that makes a mod a favorite, filled when it is one. The same button in Explore's panel and in the Library's.
std::string favorite_button(const AppState& s, const Localizer& loc, const std::string& id, bool alone = false);   // alone = no other button beside it: with its word
/// A favorite as one line of the settings file, and back (an empty id when the line cannot be read).
std::string favorite_line(const CatalogRow& r);
CatalogRow favorite_from_line(const std::string& line);
std::string share_rows_html(const AppState& s, const Localizer& loc);
std::string explore_grid_html(const AppState& s, const Localizer& loc);
/// The entry whose panel is open (the first of the list before one is chosen), and only that panel.
const CatalogRow* explore_selected(const AppState& s);
std::string explore_side_html(const AppState& s, const Localizer& loc);
std::string collections_html(const AppState& s, const Localizer& loc);
/// The modal for one of the catalog's ModalKinds; "" for any other.
std::string catalog_modal_html(const AppState& s, const Localizer& loc);

}  // namespace desmm::ui
