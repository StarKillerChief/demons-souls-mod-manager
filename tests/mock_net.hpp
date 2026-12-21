// SPDX-License-Identifier: MIT
// A mock IHttpClient (routes by URL) and helpers for GitHub release JSON. The tests never touch the network.
#pragma once

#include <algorithm>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include "desmm/http.hpp"

namespace th {

using namespace desmm;

struct Route {
    int status = 200;
    std::string body;
    bool honor_range = true;
    int fail_after = -1;          // send this many body bytes, then drop the connection (a NetworkError)
    std::string content_range_total_override;
    std::string etag;             // sent as the ETag; a request carrying it back gets a 304
    std::vector<std::pair<std::string, std::string>> headers;   // response headers (lower-case names)
    bool hide_length = false;     // a chunked answer: no Content-Length
    bool network_error = false;   // the request fails before any answer (the connection is down)
};

class MockHttp final : public IHttpClient {
public:
    std::map<std::string, std::deque<Route>> routes;
    std::vector<HttpRequest> requests;

    Status get(const HttpRequest& rq, const HttpCallbacks& cb) override {
        requests.push_back(rq);
        auto it = routes.find(rq.url);
        if (it == routes.end() || it->second.empty()) {
            HttpHead h;
            h.status = 404;
            if (cb.on_head) cb.on_head(h);
            return ok_status();
        }
        Route r = it->second.front();
        if (it->second.size() > 1) it->second.pop_front();   // the last route repeats
        if (r.network_error) return make_error(ErrorCode::NetworkError, rq.url, "The connection failed (simulated).", "Check your internet connection.");
        std::string body = r.body;
        HttpHead h;
        h.status = r.status;
        h.etag = r.etag;
        h.headers = r.headers;
        if (!r.etag.empty() && rq.if_none_match == r.etag) {
            h.status = 304;
            if (cb.on_head) cb.on_head(h);
            return ok_status();
        }
        h.total_length = r.body.size();
        if (r.status == 200 && rq.range_from && r.honor_range && *rq.range_from > 0) {
            if (*rq.range_from >= r.body.size()) {
                h.status = 416;
            } else {
                h.status = 206;
                h.range_start = *rq.range_from;
                body = r.body.substr(size_t(*rq.range_from));
            }
        }
        h.content_length = body.size();
        if (r.hide_length) {
            h.content_length.reset();
            h.total_length.reset();
        }
        if (cb.on_head && !cb.on_head(h)) return ok_status();
        size_t sent = 0;
        while (sent < body.size()) {
            const size_t n = std::min<size_t>(1000, body.size() - sent);
            if (r.fail_after >= 0 && int(sent + n) > r.fail_after) {
                const size_t part = size_t(r.fail_after) > sent ? size_t(r.fail_after) - sent : 0;
                if (part && cb.on_data) cb.on_data(body.data() + sent, part);
                return make_error(ErrorCode::NetworkError, rq.url, "The connection was lost while downloading.", "Check your internet connection.");
            }
            if (cb.on_data && !cb.on_data(body.data() + sent, n)) return ok_status();
            sent += n;
        }
        return ok_status();
    }
};


inline std::string release_json_named(const std::string& tag, const std::vector<std::tuple<std::string, std::string, std::string, uint64_t>>& assets, bool prerelease = false) {
    std::string a;
    for (size_t i = 0; i < assets.size(); ++i) {
        const auto& [name, url, digest, size] = assets[i];
        a += std::string(i ? "," : "") + R"({"name":")" + name + R"(","browser_download_url":")" + url + R"(","size":)" + std::to_string(size) +
             R"(,"content_type":"application/zip","digest":)" + (digest.empty() ? "null" : "\"" + digest + "\"") + "}";
    }
    return R"({"tag_name":")" + tag + R"(","name":"Release )" + tag + R"(","body":"Notes for )" + tag + R"(","published_at":"2026-11-01T10:00:00Z","prerelease":)" + (prerelease ? "true" : "false") + R"(,"draft":false,"assets":[)" + a + "]}";
}

}  // namespace th
