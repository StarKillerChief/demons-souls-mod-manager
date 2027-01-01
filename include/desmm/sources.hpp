// SPDX-License-Identifier: MIT
// Where mods come from besides a local file:
//   - GitHub Releases: a repo, then its release assets (the API's asset digest gives the SHA-256).
//   - Nexus Mods: an interface only. The application is not registered with Nexus yet, so no Nexus call is made
//     anywhere in this code. When it is, every request must carry the two headers from nexus_headers().
// All network access goes through IHttpClient, so tests use a mock and never touch the network.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "desmm/error.hpp"
#include "desmm/http.hpp"

namespace desmm {

struct ReleaseAsset {
    std::string name;
    std::string url;          // https download URL
    uint64_t size = 0;
    std::string sha256;       // from the API's "digest" ("sha256:<hex>"); empty when the API gave none
    std::string content_type;
    uint64_t downloads = 0;
};

struct ReleaseInfo {
    std::string repo;         // owner/name
    std::string tag;
    std::string name;
    std::string body;         // release notes (the changelog)
    std::string published_at;
    bool prerelease = false;
    bool draft = false;
    std::vector<ReleaseAsset> assets;
};

class IReleaseResolver {
public:
    virtual ~IReleaseResolver() = default;
    virtual Result<ReleaseInfo> latest(const std::string& repo) = 0;
    virtual Result<ReleaseInfo> by_tag(const std::string& repo, const std::string& tag) = 0;
    virtual Result<std::vector<ReleaseInfo>> list(const std::string& repo) = 0;
};

/// "owner/name" with only letters, digits, '.', '_' and '-'.
bool valid_github_repo(const std::string& repo);

class GitHubResolver final : public IReleaseResolver {
public:
    explicit GitHubResolver(IHttpClient& http, UrlPolicy policy = {}, std::string api_base = "https://api.github.com");
    Result<ReleaseInfo> latest(const std::string& repo) override;
    Result<ReleaseInfo> by_tag(const std::string& repo, const std::string& tag) override;
    Result<std::vector<ReleaseInfo>> list(const std::string& repo) override;

private:
    Result<std::string> fetch(const std::string& url, const std::string& repo);
    IHttpClient& http_;
    UrlPolicy policy_;
    std::string base_;
};

/// Parses one release object / an array of them (the shape of GitHub's REST API). Exposed for tests.
Result<ReleaseInfo> parse_github_release(const std::string& json, const std::string& repo);
Result<std::vector<ReleaseInfo>> parse_github_releases(const std::string& json, const std::string& repo);

/// Case-insensitive wildcard match: '*' any run, '?' one character. Used for the asset patterns of a catalog.
bool glob_match_ci(const std::string& pattern, const std::string& text);

/// Picks the asset to install. `wanted` names it (case-insensitive) or is a pattern with '*' / '?' that matches
/// exactly one asset; empty = the only .zip, else an error that lists the candidates in Diagnostic::related so the
/// caller can ask.
Result<ReleaseAsset> pick_asset(const ReleaseInfo& release, const std::string& wanted = {});

// --- Nexus (interface only) --------------------------------------------------------------------------------------------

inline constexpr const char* kNexusApplicationName = "Demons Souls Mod Manager";
/// The OAuth client id that Nexus issues when it registers this program (docs/nexus.md). It is public, not a secret. While it is
/// empty, signing in through the website is off and the personal key is used instead (test versions only).
inline constexpr const char* kNexusClientId = "";

/// The headers every Nexus API request must send (Application-Name and Application-Version).
std::vector<std::pair<std::string, std::string>> nexus_headers(const std::string& application_version);

}  // namespace desmm
