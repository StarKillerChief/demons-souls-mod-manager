// SPDX-License-Identifier: MIT
// Resumable HTTPS downloads into the manager's cache, verified with SHA-256.
//   <manager>/cache/partial/<sha256(url)>.part   an unfinished download (resumed with a Range request)
//   <manager>/cache/archives/<sha256>.zip         a verified archive, named by its content (also holds archives of
//                                                  mods installed from a file, so variants can be switched offline)
// The network is reached only through IHttpClient, so tests use a mock. HTTPS only.
#pragma once

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

#include "desmm/error.hpp"
#include "desmm/http.hpp"
#include "desmm/progress.hpp"

namespace desmm {

struct DownloadRequest {
    std::string url;
    std::string sha256;              // the expected digest; empty = the source gives none
    uint64_t size = 0;               // the expected size; 0 = unknown
    uint64_t size_slack = 0;         // bytes either way that still count as "the announced size" (a size announced in rounded kilobytes)
    bool allow_unverified = false;   // accept a download with no expected digest (its digest is then recorded locally)
    std::string label;               // shown in progress and errors
};

struct DownloadOptions {
    std::filesystem::path cache_dir;   // <manager>/cache
    UrlPolicy url_policy;
    int max_attempts = 3;              // per download, for network errors and 5xx / 408 / 429
    int retry_delay_ms = 1000;         // doubles each attempt; 0 in tests
    int timeout_ms = 30000;
    /// No download is ever larger than this; one of unknown size is cut here. A known size is cut at itself plus its slack.
    uint64_t max_size = 8ull << 30;   // ZipLimits::max_archive_size: a bigger archive would be refused anyway
    std::vector<std::pair<std::string, std::string>> headers;   // extra request headers
};

struct Downloaded {
    std::filesystem::path path;
    std::string sha256;
    uint64_t size = 0;
    bool verified = false;     // matched an expected digest
    bool from_cache = false;
};

/// Reports step "download" between `lo` and the 90% point of the slice, then step "verify" up to `hi`.
Result<Downloaded> download_to_cache(IHttpClient& http, const DownloadRequest& request, const DownloadOptions& options,
                                     const OpContext& ctx = {}, double lo = 0, double hi = 100);

/// Copies a local archive into <cache>/archives/<sha256>.zip (unless it is there). Returns the cached path and digest.
Result<Downloaded> cache_local_archive(const std::filesystem::path& file, const std::filesystem::path& cache_dir, const OpContext& ctx = {},
                                       double lo = 0, double hi = 100);

std::filesystem::path archive_cache_path(const std::filesystem::path& cache_dir, const std::string& sha256);

}  // namespace desmm
