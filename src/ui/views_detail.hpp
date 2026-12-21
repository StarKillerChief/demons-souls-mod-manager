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
std::string notice(const std::string& kind, const std::string& bang, const std::string& body, const std::string& extra = {});
std::string plural(const Localizer& loc, const std::string& key, size_t n, std::vector<std::string> args = {});
std::string job_bar(const Localizer& loc, const Job& j);
std::string upper_utf8(const std::string& s);
/// Upper case of text that is already RML (tags and entities untouched); and of plain text, escaped.
std::string upper_html(const std::string& s);
std::string html_escape_up(const std::string& s);
/// The analysis's notes (what Soulbrandt cannot load, and why) as notices; "" when there is nothing to say.
/// Convert/Block first; a Low or Info finding is a quiet info notice. `limit` caps how many are shown.
std::string compat_notices_html(const Localizer& loc, const std::string& lang, const CompatInfo& c, size_t limit = 2);

}  // namespace desmm::ui::detail
