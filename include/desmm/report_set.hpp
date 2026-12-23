// SPDX-License-Identifier: MIT
// The player's current mod set, as a problem report carries it: a collection code, so the same list can be built again.
#pragma once

#include <string>
#include <vector>

#include "desmm/collection.hpp"

namespace desmm {

struct ReportSet {
    bool any = false;                     // false: no mods installed
    int on = 0;                           // mods switched on
    std::string collection;               // the name of a saved collection that still matches what is on ("" = made for this report)
    std::string code;                     // "" when the list does not fit in a code
    std::string file_text;                // the same list as a collection file
    std::vector<std::string> from_file;   // mods on that came from a file (no catalog entry), by name
};

/// A folder name that looks like a path (it could carry a user name): a report leaves it out.
bool looks_like_path(const std::string& name);
/// Same mods switched on, in the same order; versions and variants are compared when both sides have one.
bool same_mods_on(const Collection& a, const Collection& b);
/// `current`: every installed mod in load order. `saved`: collections the player installed or saved, newest first.
/// Nothing is stored.
ReportSet make_report_set(Collection current, const std::vector<Collection>& saved);

/// The collections remembered for reports: a small file beside the manager's other data (not the Collections page).
std::vector<Collection> read_recent_collections(const std::string& file);
bool remember_recent_collection(const std::string& file, const std::string& collection_file_text);

}  // namespace desmm
