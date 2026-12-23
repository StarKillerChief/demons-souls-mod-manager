// SPDX-License-Identifier: MIT
#include "desmm/http.hpp"

#include "desmm/util.hpp"

namespace desmm {

std::string url_for_messages(std::string_view url) { return std::string(url.substr(0, url.find_first_of("?#")).substr(0, 120)); }

Status validate_url(std::string_view url, const UrlPolicy& policy) {
    auto bad = [&](const std::string& why, ErrorCode code = ErrorCode::InsecureUrl) {
        return make_error(code, url_for_messages(url), "The address \"" + url_for_messages(url) + "\" cannot be used: " + why + ".",
                          "Use an https:// address.");
    };
    if (url.empty() || url.size() > 2048) return bad("it is empty or too long");
    for (char c : url)
        if (static_cast<unsigned char>(c) <= 0x20 || c == 0x7F) return bad("it contains spaces or control characters");
    std::string_view rest;
    if (url.substr(0, 8) == "https://") {
        rest = url.substr(8);
    } else if (policy.allow_loopback_http && url.substr(0, 7) == "http://") {
        rest = url.substr(7);
        const bool loop = rest.substr(0, 9) == "127.0.0.1" || rest.substr(0, 9) == "localhost";
        if (!loop) return bad("plain http is only allowed for the local machine");
    } else {
        return bad("it does not start with https://");
    }
    const auto slash = rest.find_first_of("/?#");
    const std::string_view authority = rest.substr(0, slash);
    if (authority.empty()) return bad("it has no host name");
    if (authority.find('@') != std::string_view::npos) return bad("it contains a user name or password");
    return ok_status();
}

#ifndef _WIN32
std::unique_ptr<IHttpClient> make_default_http_client() { return nullptr; }  // Linux: no HTTP client yet (the manager targets Windows first)
#endif

}  // namespace desmm
