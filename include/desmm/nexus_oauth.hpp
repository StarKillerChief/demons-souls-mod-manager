// SPDX-License-Identifier: MIT
// Signing in to Nexus through the player's own browser: OAuth 2.0 with PKCE (modding.wiki/en/api/oauth2-guide, RFC 7636, RFC 8252).
//
//   1. a listener opens on this computer only (127.0.0.1, a fixed port that is registered with Nexus);
//   2. the browser opens Nexus's own page, where the player signs in and agrees; this program never sees the password;
//   3. Nexus sends the browser back to the listener with a code that works once, and only together with a secret (the
//      verifier) that never left this program;
//   4. the code is exchanged for a session: a short-lived access token and a refresh token.
//
// The session is kept encrypted by Windows (DpapiKeyStore) and only ever travels to users.nexusmods.com and api.nexusmods.com.
// Nothing here is logged. The whole flow is off while there is no client id (Nexus issues it).
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "desmm/error.hpp"
#include "desmm/http.hpp"
#include "desmm/nexus.hpp"

namespace desmm {

/// Random bytes from the system's generator, base64url without padding (32 bytes = 43 characters). Empty when it fails.
std::string oauth_random(size_t bytes);
std::string base64url_encode(const std::string& bytes);
std::string base64url_decode(const std::string& text);   // "" when it is not base64url
/// base64url(SHA-256(verifier)): the S256 method.
std::string pkce_challenge(const std::string& verifier);
std::string oauth_authorize_url(const NexusOAuthConfig& c, const std::string& state, const std::string& challenge);

/// What one request to the listener means.
struct OAuthCallback {
    enum class Kind { Ignore, Code, Denied } kind = Kind::Ignore;   // Ignore: not ours (a wrong state, another path, a favicon): keep waiting
    std::string code;
};
/// `head` is the request up to the blank line. Only "GET /callback?..." with our Host and our state counts.
OAuthCallback parse_oauth_callback(const std::string& head, uint16_t port, const std::string& state);

/// The exchange and the renewal. A refusal by Nexus (400, 401, 403) is NexusSignInRequired: the session is over. Anything
/// else (no network, a busy server) is another code, and the session is still good.
Result<NexusSession> oauth_exchange(IHttpClient& http, const NexusOAuthConfig& c, const std::string& app_version, const std::string& code, const std::string& verifier, int64_t now);
Result<NexusSession> oauth_refresh(IHttpClient& http, const NexusOAuthConfig& c, const std::string& app_version, const NexusSession& old, int64_t now);
/// Tells Nexus that the session is over. Best effort, short.
void oauth_revoke(IHttpClient& http, const NexusOAuthConfig& c, const std::string& app_version, const NexusSession& s);

/// Who the session belongs to, read from the access token (a JWT that came straight from Nexus over TLS). Only used to show a
/// name and "Premium": what a session may do is decided by Nexus, on every request.
Result<NexusUser> user_from_access_token(const std::string& jwt);

struct NexusOAuthLogin {
    std::function<void(const std::string& url)> open_browser;
    const std::atomic<bool>* cancel = nullptr;
    int total_timeout_ms = 5 * 60 * 1000;
    std::string app_version;
    std::string page_ok, page_denied;    // plain text of the page the browser ends on ("" = English)
    std::function<int64_t()> clock;      // null = the system clock
};
Result<NexusSession> nexus_oauth_login(IHttpClient& http, const NexusOAuthConfig& c, const NexusOAuthLogin& o);

}  // namespace desmm
