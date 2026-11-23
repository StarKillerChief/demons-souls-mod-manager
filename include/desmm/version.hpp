// SPDX-License-Identifier: MIT
// Comparing the version strings authors put on releases ("v1.2.3", "2.0", "0.4.0-beta.2"). Lenient on purpose:
// release tags in the wild are not always semver. When either side has no leading number the two cannot be ordered
// and the caller must not claim an update.
#pragma once

#include <string>

namespace desmm {

/// -1, 0, 1. `comparable` (optional) is false when either string does not start with a number (then 0 is returned).
/// A leading "v" is ignored; missing numeric parts count as 0 ("1.2" == "1.2.0"); "+build" is ignored; a version
/// with a pre-release tag ("-beta.2") is older than the same number without one.
int compare_versions(const std::string& a, const std::string& b, bool* comparable = nullptr);

/// True when `latest` is a newer version than `installed` and both can be ordered.
bool is_newer_version(const std::string& latest, const std::string& installed);

}  // namespace desmm
