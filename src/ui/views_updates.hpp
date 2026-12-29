// SPDX-License-Identifier: MIT
// The window's pieces about newer versions, untested Soulbrandt versions, problem reports and playing with friends.
#pragma once

#include <cstdint>
#include <string>

#include "ui/app_state.hpp"
#include "ui/loc.hpp"

namespace desmm::ui {

bool manager_update_available(const AppState& s);
/// A Soulbrandt newer than the installed one is published.
bool game_update_available(const AppState& s);
/// The INSTALLED Soulbrandt is newer than the highest one this program was tested with.
bool game_untested(const AppState& s);

/// In the strip under the header, where the program's name and version stand while there is nothing newer.
std::string game_update_button(const AppState& s, const Localizer& loc);
std::string manager_update_button(const AppState& s, const Localizer& loc);
/// The dialogs SoulbrandtUpdate, SelfUpdate, SelfUpdating and SelfUpdateFailed.
std::string update_modal_html(const AppState& s, const Localizer& loc);
/// The details panel of an adapted mod on an untested Soulbrandt ("" otherwise).
std::string adapted_card_html(const AppState& s, const Localizer& loc, const ModRow& m);
/// The line above Explore's list on an untested Soulbrandt ("" otherwise).
std::string untested_line_html(const AppState& s, const Localizer& loc);
/// The fixed banner at the foot of the library list. With a gameplay mod on it says what stays online and what does not.
std::string coop_banner_html(const Localizer& loc, bool gameplay_on, size_t on, size_t total, const std::string& folder_glyph, bool reloaded, const std::string& reload_glyph);

/// What a problem report's prefilled issue carries. No paths, user names or keys: only versions, the mod's name and its page.
struct IssueFacts {
    std::string manager_version, game_version;
    std::string mod_name, mod_version;
    int64_t nexus_mod_id = 0;
    std::string report_file;   // the saved .zip's file name (never its folder)
    ReportSet mods;            // the current mod set (default: left out)
};

/// The longest address opened in the browser: platform_ui's own cap, under Windows' 2083 and far under where GitHub
/// starts answering with an error (about 6,500 characters, measured 2026-12-23).
inline constexpr size_t kMaxIssueUrl = 2000;

struct Issue {
    std::string url;
    std::string clipboard;     // what did not fit in the address and has to be pasted ("" = nothing)
};
Issue build_issue(const Localizer& loc, const IssueFacts& facts);
/// The block of the report dialog about the mods that go with it (`full`: with the code; else only the tick).
/// The page of an installed mod, where its author reads comments ("" = none known).
std::string mod_page_of(const ModRow& m);
/// The page a Library row leads to: its own, else the one its catalog entry names ("" = none).
std::string library_page_of(const AppState& s, const ModRow& m);
/// "https://github.com/<owner>/..." -> the owner ("" for any other address).
std::string github_owner(const std::string& page);
/// What the clipboard carries to an author's page: the mod, both programs' versions and an empty "what happened".
std::string author_message(const AppState& s, const Localizer& loc, const ModRow& m);
/// A prefilled GitHub issue that asks for something: a mod's update, or that a mod works here.
std::string build_request_url(const AppState& s, const Localizer& loc);
/// "This mod is for the PS3 game": the same place, with the mod's page already written.
std::string wrong_ps5_url(const AppState& s, const Localizer& loc, const CatalogRow& row);
/// Where the player is inside "Report and request": the path, and the step of the report.
std::string report_crumbs_html(const AppState& s, const Localizer& loc);
/// The two windows of "Problems and requests" (ModalKind::Help and HelpMods).
std::string help_modal_html(const AppState& s, const Localizer& loc);

std::string report_mods_html(const AppState& s, const Localizer& loc, bool full);

}  // namespace desmm::ui
