// SPDX-License-Identifier: MIT
// The compatibility analysis (docs/compatibility.md) in the shape the window shows. One place decides what a mod "needs":
// the cards, the panels, the filters, the install gate and the Library's "Needs attention" all read the same CompatInfo.
#pragma once

#include <string>

#include "desmm/compat.hpp"
#include "ui/model.hpp"

namespace desmm::ui {

CompatInfo compat_info_of(const desmm::CompatReport& report);

/// Nexus mods the manager is known to adapt while installing them (Better Archstones, Storm Ruler Anywhere, Unisex Armor
/// Simplified): their cards and panels say so before the download instead of "needs a program".
bool adapts_on_install(int64_t nexus_mod_id);

/// The text-only check of a catalog entry (Nexus page), before any download. `file` narrows the file names to that one file.
/// Cached by entry: the cards ask on every redraw.
const CompatInfo& compat_of_row(const CatalogRow& row);
CompatInfo compat_of_file(const CatalogRow& row, const CatalogVariantRow& file);

/// A note's sentence in the window's language ("pt..." gets the PT-BR text, everything else the English reason).
std::string compat_note_text(const CompatNote& n, const std::string& lang);
/// The sentence to put first: the strongest note's, or "".
std::string compat_headline(const CompatInfo& c, const std::string& lang);

}  // namespace desmm::ui
