// SPDX-License-Identifier: MIT
// RML for each part of the window, built from AppState (the same approach as the approved mockup, which renders each
// screen from a state object). No RmlUi types here: the output is a string, so the views are unit testable and the
// window just sets it as the inner RML of a container.
#pragma once

#include <string>

#include "ui/app_state.hpp"
#include "ui/loc.hpp"

namespace desmm::ui {

std::string html_escape(const std::string& s);
/// A mod's name as the player reads it (the built-in translation and the merged pack have names in the UI language; the key never changes).
std::string display_name(const Localizer& loc, const std::string& name);
std::string human_size(uint64_t bytes);
/// A flat, muted colour for a mod's list thumbnail, from its name.
uint32_t swatch_for(const std::string& name);
/// The style of a mod picture box: its flat colour (shown while the picture loads or when there is none) and the cached picture over it, cropped to fill the box and centred.
std::string picture_style(const AppState& s, const std::string& catalog_id, uint32_t swatch);
/// "today, 21:40" / "15/11, 02:11" from a unix time (local time), `now` for "today".
std::string when_text(const Localizer& loc, int64_t created, int64_t now);
/// The restore point's label in the UI language (automatic points are stored in English by the core).
std::string restore_label(const Localizer& loc, const RestoreRow& r);
/// Plain-language text for a core error, in the UI language (falls back to the core's English text).
std::string error_text(const Localizer& loc, const ErrorInfo& e);
/// The step name shown under a progress bar.
std::string step_text(const Localizer& loc, const Job& j);

std::string view_titlebar_title(const Localizer& loc);
/// The button that shows the page's first / second tab (L2 / R2, LT / RT, Home / End).
std::string filters_glyph(const AppState& s);   // the button that jumps to the filters on Explore
std::string page_tab_glyph(const AppState& s, bool next);
std::string view_brand(const AppState& s, const Localizer& loc);
std::string view_nav(const AppState& s, const Localizer& loc);     // the tabs in the header band
bool can_play(const AppState& s);
std::string view_play(const AppState& s, const Localizer& loc);
std::string view_gamepill(const AppState& s, const Localizer& loc);
std::string view_screen(const AppState& s, const Localizer& loc);
std::string view_tray(const AppState& s, const Localizer& loc);
std::string view_foot(const AppState& s, const Localizer& loc);
std::string view_prompts(const AppState& s, const Localizer& loc);   // the footer's left half: what each button does now
// --- what covers the window (views_overlay.cpp) ---
std::string view_osk(const AppState& s, const Localizer& loc);       // "" when closed
std::string view_viewer(const AppState& s, const Localizer& loc);    // "" when closed
/// The panel's picture with its strip; "" when nothing is known of that mod's pictures.
/// The rows of the Restore page: points `first`..`last` of the list are shown as one.
struct RestoreGroup {
    size_t first = 0, last = 0;
    bool merge = false;   // made by the automatic texture merge
};
RestoreGroup restore_group(const Localizer& loc, const std::vector<RestoreRow>& all, size_t at, int64_t now);
std::string gallery_html(const AppState& s, const Localizer& loc, const std::string& id);
const MediaSet* media_of(const AppState& s, const std::string& id);  // null when it has nothing to show
std::string media_key(const ModRow& m);                              // a Library mod's name in AppState::media
std::string shown_media(const AppState& s);                          // whose pictures the panel shows ("" = none)
std::string osk_fn_glyph(const AppState& s, OskFn f);
std::string accept_name(const AppState& s, const Localizer& loc);    // "X" | "A" | "Enter"
std::string view_modal(const AppState& s, const Localizer& loc);   // "" when none is open
std::string view_drop(const AppState& s, const Localizer& loc);
/// The message that floats above the footer (right side, wrapped, with a close button); empty when there is none.
std::string view_toast(const AppState& s, const Localizer& loc);

int job_percent(const Job& j);

}  // namespace desmm::ui
