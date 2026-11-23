// SPDX-License-Identifier: MIT
// The core's catalog types turned into the plain rows the window shows (shared by the real and the fixture Backend).
#pragma once

#include "desmm/catalog.hpp"
#include "ui/model.hpp"

namespace desmm::ui {

CatalogRow catalog_row_of(const CatalogEntry& entry, const CatalogData& data);
CollectionRow collection_row_of(const Collection& collection, const CatalogData& data);
CatalogView catalog_view_of(const CatalogData& data);

}  // namespace desmm::ui
