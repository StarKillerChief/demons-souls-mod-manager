// SPDX-License-Identifier: MIT
#include "desmm/sources.hpp"

#include <algorithm>

#include "desmm/json.hpp"
#include "desmm/sha256.hpp"
#include "desmm/zip_reader.hpp"
#include "desmm/util.hpp"

namespace desmm {
namespace {

bool repo_char(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'; }

std::string pct_encode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string o;
    for (unsigned char c : s) {
        if (repo_char(char(c))) {
            o.push_back(char(c));
        } else {
            o.push_back('%');
            o.push_back(hex[c >> 4]);
            o.push_back(hex[c & 15]);
        }
    }
    return o;
}

ReleaseInfo release_from(const Json& j, const std::string& repo) {
    ReleaseInfo r;
    r.repo = repo;
    r.tag = j.str("tag_name");
    r.name = j.str("name");
    r.body = j.str("body");
    r.published_at = j.str("published_at");
    r.prerelease = j.bool_or("prerelease");
    r.draft = j.bool_or("draft");
    if (const Json* a = j.get("assets"); a && a->is_array()) {
        for (const Json& e : a->array) {
            ReleaseAsset as;
            as.name = e.str("name");
            as.url = e.str("browser_download_url");
            as.size = uint64_t(e.int_or("size"));
            as.downloads = uint64_t(std::max<int64_t>(0, e.int_or("download_count")));
            as.content_type = e.str("content_type");
            const std::string digest = e.str("digest");   // "sha256:<hex>"
            if (digest.compare(0, 7, "sha256:") == 0 && is_sha256_hex(digest.substr(7))) as.sha256 = ascii_lower(digest.substr(7));
            if (!as.name.empty() && !as.url.empty()) r.assets.push_back(std::move(as));
        }
    }
    return r;
}

Diagnostic bad_listing(const std::string& repo) {
    return make_error(ErrorCode::NetworkError, repo, "GitHub's answer for \"" + repo + "\" could not be understood.", "Try again later.");
}

}  // namespace

bool valid_github_repo(const std::string& repo) {
    const size_t slash = repo.find('/');
    if (slash == std::string::npos || slash == 0 || slash + 1 >= repo.size() || repo.find('/', slash + 1) != std::string::npos) return false;
    if (repo.size() > 140) return false;
    for (char c : repo)
        if (c != '/' && !repo_char(c)) return false;
    const std::string owner = repo.substr(0, slash), name = repo.substr(slash + 1);
    return owner != "." && owner != ".." && name != "." && name != "..";
}

Result<ReleaseInfo> parse_github_release(const std::string& json, const std::string& repo) {
    auto j = Json::parse(json);
    if (!j.ok() || !j->is_object() || !j->get("tag_name")) return bad_listing(repo);
    return release_from(j.value(), repo);
}

Result<std::vector<ReleaseInfo>> parse_github_releases(const std::string& json, const std::string& repo) {
    auto j = Json::parse(json);
    if (!j.ok() || !j->is_array()) return bad_listing(repo);
    std::vector<ReleaseInfo> out;
    for (const Json& e : j->array)
        if (e.is_object() && e.get("tag_name")) out.push_back(release_from(e, repo));
    return out;
}

GitHubResolver::GitHubResolver(IHttpClient& http, UrlPolicy policy, std::string api_base) : http_(http), policy_(policy), base_(std::move(api_base)) {}

Result<std::string> GitHubResolver::fetch(const std::string& url, const std::string& repo) {
    if (auto st = validate_url(url, policy_); !st.ok()) return st.error();
    HttpRequest rq;
    rq.url = url;
    rq.headers = {{"Accept", "application/vnd.github+json"}, {"X-GitHub-Api-Version", "2022-11-28"}};
    std::string body;
    int status = 0;
    HttpCallbacks cb;
    cb.on_head = [&](const HttpHead& h) {
        status = h.status;
        return h.status == 200;
    };
    cb.on_data = [&](const void* d, size_t n) {
        body.append(static_cast<const char*>(d), n);
        return body.size() < (16u << 20);
    };
    Status st = http_.get(rq, cb);
    if (!st.ok()) return st.error();
    if (status == 404) return make_error(ErrorCode::ReleaseNotFound, repo, "GitHub has no release like that for \"" + repo + "\".", "Check the repository name and that it has published releases.");
    if (status == 403 || status == 429)
        return make_error(ErrorCode::HttpStatus, repo, "GitHub is limiting requests right now.", "Wait a few minutes and try again.");
    if (status != 200) return make_error(ErrorCode::HttpStatus, repo, "GitHub answered with error " + std::to_string(status) + ".", "Try again later.");
    return body;
}

Result<ReleaseInfo> GitHubResolver::latest(const std::string& repo) {
    if (!valid_github_repo(repo)) return make_error(ErrorCode::InvalidArgument, repo, "\"" + repo + "\" is not a GitHub repository name (use owner/name).", "");
    auto body = fetch(base_ + "/repos/" + repo + "/releases/latest", repo);
    if (!body.ok()) return body.error();
    return parse_github_release(body.value(), repo);
}

Result<ReleaseInfo> GitHubResolver::by_tag(const std::string& repo, const std::string& tag) {
    if (!valid_github_repo(repo)) return make_error(ErrorCode::InvalidArgument, repo, "\"" + repo + "\" is not a GitHub repository name (use owner/name).", "");
    if (tag.empty() || tag.size() > 100) return make_error(ErrorCode::InvalidArgument, tag, "The release tag is empty or too long.", "");
    auto body = fetch(base_ + "/repos/" + repo + "/releases/tags/" + pct_encode(tag), repo);
    if (!body.ok()) return body.error();
    return parse_github_release(body.value(), repo);
}

Result<std::vector<ReleaseInfo>> GitHubResolver::list(const std::string& repo) {
    if (!valid_github_repo(repo)) return make_error(ErrorCode::InvalidArgument, repo, "\"" + repo + "\" is not a GitHub repository name (use owner/name).", "");
    auto body = fetch(base_ + "/repos/" + repo + "/releases?per_page=30", repo);
    if (!body.ok()) return body.error();
    return parse_github_releases(body.value(), repo);
}

bool glob_match_ci(const std::string& pattern, const std::string& text) {
    const std::string p = ascii_lower(pattern), t = ascii_lower(text);
    size_t pi = 0, ti = 0, star = std::string::npos, mark = 0;
    while (ti < t.size()) {
        if (pi < p.size() && (p[pi] == '?' || p[pi] == t[ti])) {
            ++pi;
            ++ti;
        } else if (pi < p.size() && p[pi] == '*') {
            star = pi++;
            mark = ti;
        } else if (star != std::string::npos) {
            pi = star + 1;
            ti = ++mark;
        } else {
            return false;
        }
    }
    while (pi < p.size() && p[pi] == '*') ++pi;
    return pi == p.size();
}

Result<ReleaseAsset> pick_asset(const ReleaseInfo& r, const std::string& wanted) {
    auto lower_ends = [](const std::string& s, const char* tail) {
        const std::string l = ascii_lower(s);
        const std::string t = tail;
        return l.size() >= t.size() && l.compare(l.size() - t.size(), t.size(), t) == 0;
    };
    if (!wanted.empty()) {
        for (const ReleaseAsset& a : r.assets)
            if (ascii_lower(a.name) == ascii_lower(wanted)) return a;
        if (wanted.find_first_of("*?") != std::string::npos) {   // a pattern from a catalog: "Mod-*-soft.zip"
            std::vector<const ReleaseAsset*> hits;
            for (const ReleaseAsset& a : r.assets)
                if (glob_match_ci(wanted, a.name)) hits.push_back(&a);
            if (hits.size() > 1) {   // several: prefer .zip, then the other kinds we can open
                std::vector<const ReleaseAsset*> zips, others;
                for (const ReleaseAsset* a : hits) {
                    if (lower_ends(a->name, ".zip") || lower_ends(a->name, ".bmod")) zips.push_back(a);
                    else if (archive_name_openable(a->name)) others.push_back(a);
                }
                if (zips.size() == 1) return *zips[0];
                if (zips.empty() && others.size() == 1) return *others[0];
            }
            if (hits.size() == 1) return *hits[0];
            std::vector<std::string> names;
            for (const ReleaseAsset* a : hits) names.push_back(a->name);
            if (hits.empty())
                for (const ReleaseAsset& a : r.assets) names.push_back(a.name);
            return make_error(ErrorCode::AssetNotFound, wanted, hits.empty() ? "The release " + r.tag + " has no file that matches \"" + wanted + "\"." : "The release " + r.tag + " has several files that match \"" + wanted + "\".",
                              "Pick one of the release's files.", names);
        }
        std::vector<std::string> names;
        for (const ReleaseAsset& a : r.assets) names.push_back(a.name);
        return make_error(ErrorCode::AssetNotFound, wanted, "The release " + r.tag + " has no file named \"" + wanted + "\".", "Pick one of the release's files.", names);
    }
    // The only .zip wins; with no .zip, the only .7z / .rar (when this build can open them).
    std::vector<const ReleaseAsset*> zips, others;
    for (const ReleaseAsset& a : r.assets) {
        if (lower_ends(a.name, ".zip") || lower_ends(a.name, ".bmod")) zips.push_back(&a);
        else if (archive_name_openable(a.name)) others.push_back(&a);
    }
    if (zips.size() == 1) return *zips[0];
    std::vector<std::string> names;
    if (zips.empty()) {
        if (others.size() == 1) return *others[0];
        if (others.size() > 1) {
            for (const ReleaseAsset* a : others) names.push_back(a->name);
            return make_error(ErrorCode::AssetNotFound, r.repo, "The release " + r.tag + " has several mod files, so it is not clear which one to install.", "Pick one of them.", names);
        }
        bool other = false;
        for (const ReleaseAsset& a : r.assets) {
            names.push_back(a.name);
            if (lower_ends(a.name, ".7z") || lower_ends(a.name, ".rar") || is_multi_volume_name(a.name)) other = true;
        }
        if (other)
            return make_error(ErrorCode::Unsupported, r.repo, archive_formats_7z_rar_available() ? "This release only has files this version cannot open (split archives)." : "This release only has .7z or .rar files, which this build cannot open.",
                              "Ask the author for a single .zip, or unpack it yourself.", names);
        return make_error(ErrorCode::AssetNotFound, r.repo, "The release " + r.tag + " has no mod file (.zip, .7z or .rar) to install.", "Check the repository's releases page.", names);
    }
    for (const ReleaseAsset* a : zips) names.push_back(a->name);
    return make_error(ErrorCode::AssetNotFound, r.repo, "The release " + r.tag + " has several .zip files, so it is not clear which one to install.", "Pick one of them.", names);
}

std::vector<std::pair<std::string, std::string>> nexus_headers(const std::string& application_version) {
    return {{"Application-Name", kNexusApplicationName}, {"Application-Version", application_version}};
}

}  // namespace desmm
