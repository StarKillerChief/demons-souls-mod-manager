// SPDX-License-Identifier: MIT
// The core's catalog types turned into the plain rows the window shows (shared by the real and the fixture Backend).
#pragma once

#include "desmm/catalog.hpp"
#include "ui/model.hpp"

namespace desmm::ui {

/// "pt-BR text<TAB>English text" (one text when both are the same); pick_text() takes the right one.
std::string both_languages(const LText& t);
CatalogRow catalog_row_of(const CatalogEntry& entry, const CatalogData& data);
CollectionRow collection_row_of(const Collection& collection, const CatalogData& data);
/// Two codes of the same mods, versions and order have the same key; and the keys of what "Generate" just made (code and file).
std::string collection_key(const Collection& c);
std::vector<std::string> collection_keys(const ShareResult& made);
CatalogView catalog_view_of(const CatalogData& data);

}  // namespace desmm::ui
