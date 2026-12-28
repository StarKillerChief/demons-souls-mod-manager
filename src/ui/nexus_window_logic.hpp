// SPDX-License-Identifier: MIT
// The rules of the Nexus download window that need no window: which addresses may load, what may go into a log, what
// name a received file gets and whether it is the file that was expected. See docs/requirements.md.
#pragma once

#include <cstdint>
#include <string>

namespace desmm::ui {

struct Address {
    std::string scheme, host, port, path, query;   // scheme and host in lower case
};
/// scheme://[user@]host[:port]/path?query. False when there is no "://" or no host.
bool parse_address(const std::string& url, Address& out);

enum class NavVerdict {
    Load,           // may be the page of the window: https on nexusmods.com or a subdomain
    DownloadOnly,   // Nexus's file servers: may turn into a download, never stays as a page
    Nxm,            // the "Mod Manager Download" button's link
    External,       // to the default browser (only asked for on a click)
    Drop,
};
NavVerdict nexus_navigation_verdict(const std::string& url, bool user_gesture);
/// A file may be received from this address.
bool nexus_download_allowed(const std::string& url);
/// The player is on Nexus's sign-in (or other account) pages. Decided from the address only.
bool is_sign_in_address(const std::string& url);
/// Nexus's sign-in page, which goes on to `then` (a page of the site) once the player is in.
std::string sign_in_address(const std::string& then);
/// The address is the files page of this mod.
bool is_mod_page(const std::string& url, int64_t mod_id);

/// What may be written to a log: scheme, host, path and the file id. Every other query value and the fragment are gone.
std::string redact_address(const std::string& url);

/// One file name: no folders, no characters Windows refuses, no device names. "" when nothing is left.
std::string safe_file_name(const std::string& name);
/// The server's name for a download: Content-Disposition, else the last part of the address. Sanitised.
std::string download_file_name(const std::string& content_disposition, const std::string& url);
bool download_name_ok(const std::string& expected, const std::string& name);
/// How fast the pointer goes for a stick pushed this far (-1..1 each way), in device-independent pixels a second.
void pointer_speed(float x, float y, float& vx, float& vy);

bool download_size_ok(uint64_t expected, uint64_t slack, uint64_t actual);

}  // namespace desmm::ui
