// SPDX-License-Identifier: MIT
// Small RML helpers shared by views.cpp and views_catalog.cpp. Not part of the views' public interface.
#pragma once

#include <string>
#include <vector>

#include "ui/app_state.hpp"
#include "ui/loc.hpp"

namespace desmm::ui::detail {

std::string hex6(uint32_t color);
/// A button. `nav` is the focus group; a disabled button has no action and is not focusable.
std::string btn(const std::string& cls, const std::string& act, const std::string& nav, const std::string& inner, bool disabled = false);
std::string ico(const std::string& name);
/// A mod that shuffles the game's items, by its name: what this program does by itself (see views_random).
bool item_randomizer(const std::string& name);
std::string file_fate(const Localizer& loc, const std::string& fate);
std::string notice(const std::string& kind, const std::string& bang, const std::string& body, const std::string& extra = {});
std::string plural(const Localizer& loc, const std::string& key, size_t n, std::vector<std::string> args = {});
std::string job_bar(const Localizer& loc, const Job& j);
std::string upper_utf8(const std::string& s);
/// Upper case of text that is already RML (tags and entities untouched); and of plain text, escaped.
std::string upper_html(const std::string& s);
std::string html_escape_up(const std::string& s);
/// A mod's name inside a sentence: marked with mod_name() when the text is put together, bold (and without its quotes) after html_names().
std::string mod_name(const std::string& name);
std::string html_names(const std::string& text);
/// For sentences that come ready made: the quoted names of installed mods become bold.
std::string html_names(const std::string& text, const std::vector<ModRow>& mods);
/// The analysis's notes (what Soulbrandt cannot load, and why) as notices; "" when there is nothing to say.
/// Convert/Block first; a Low or Info finding is a quiet info notice. `limit` caps how many are shown.
std::string compat_notices_html(const Localizer& loc, const std::string& lang, const CompatInfo& c, size_t limit = 2, const std::string& ps5_button = {});

}  // namespace desmm::ui::detail
