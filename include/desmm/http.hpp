// SPDX-License-Identifier: MIT
// Minimal HTTP GET abstraction for the catalog and the downloader. The default implementation is WinHTTP
// (platform HTTP: system TLS, proxy and certificate store; no extra dependency). Tests inject a mock
// client through the same interface.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "desmm/error.hpp"

namespace desmm {

/// HTTPS only. `allow_loopback_http` exists for tests and local development
/// and only admits http://127.0.0.1 and http://localhost; it is never enabled by the shipped defaults.
struct UrlPolicy {
    bool allow_loopback_http = false;
};

/// Rejects non-HTTPS URLs, embedded credentials, control characters and over-long URLs.
Status validate_url(std::string_view url, const UrlPolicy& policy);

/// An address as it may appear in an error or a log: without the query and fragment (signed links and download keys
/// live there), at most 120 characters.
std::string url_for_messages(std::string_view url);

struct HttpRequest {
    std::string url;
    std::optional<uint64_t> range_from;  // "Range: bytes=N-"
    std::string if_none_match;           // ETag for conditional GET
    /// "GET" (the default) or "POST". A body is only sent with POST; `Content-Type` goes in `headers`.
    std::string method = "GET";
    std::string body;
    /// Extra request headers (name, value), e.g. `Accept` or an API token for a private catalog. The caller owns
    /// the secret; the client never logs header values. Names and values must not contain CR or LF (such a
    /// request fails with InsecureUrl instead of being sent).
    std::vector<std::pair<std::string, std::string>> headers;
    int timeout_ms = 30000;
    /// Do not follow any redirect: the 3xx answer is returned as it is. A request with an `apikey` or `Authorization` header is never
    /// redirected, whatever this says (the headers would travel to wherever the redirect points).
    bool no_redirect = false;
};

struct HttpHead {
    int status = 0;
    std::optional<uint64_t> content_length;  // length of THIS response's body
    std::optional<uint64_t> total_length;    // full resource length (from Content-Range on a 206, else content_length)
    uint64_t range_start = 0;                // first byte of the body within the resource
    std::string etag;
    std::string final_url;                     // where the answer really came from, after redirects ("" = the client cannot say)
    /// Every response header, names lower-cased. Used for rate-limit information; values are never logged.
    std::vector<std::pair<std::string, std::string>> headers;
    /// The first value of `name` (lower case), or "".
    std::string header(const std::string& name) const {
        for (const auto& h : headers)
            if (h.first == name) return h.second;
        return {};
    }
};

struct HttpCallbacks {
    /// Called once with the response head. Return false to abort (the body is not read).
    std::function<bool(const HttpHead&)> on_head;
    /// Called for each body chunk. Return false to abort the transfer.
    std::function<bool(const void* data, size_t size)> on_data;
};

class IHttpClient {
public:
    virtual ~IHttpClient() = default;
    /// Performs one GET. Returns an error for transport failures, including a body that ends before its
    /// Content-Length (code NetworkError). A callback aborting the transfer is NOT an error (returns ok).
    virtual Status get(const HttpRequest& request, const HttpCallbacks& callbacks) = 0;
};

/// The platform client (WinHTTP on Windows). nullptr on platforms without an implementation yet.
std::unique_ptr<IHttpClient> make_default_http_client();

}  // namespace desmm
