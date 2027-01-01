// SPDX-License-Identifier: MIT
// WinHTTP implementation of IHttpClient. Windows only; every Win32 call for networking lives in this file.
#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>

#include <cctype>
#include <string>
#include <vector>

#include "desmm/http.hpp"
#include "desmm/util.hpp"

namespace desmm {
namespace {

struct Handle {
    HINTERNET h = nullptr;
    Handle() = default;
    explicit Handle(HINTERNET x) : h(x) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { if (h) WinHttpCloseHandle(h); }
};

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::wstring query_header(HINTERNET req, DWORD level, const wchar_t* name = WINHTTP_HEADER_NAME_BY_INDEX) {
    DWORD len = 0;
    WinHttpQueryHeaders(req, level, name, WINHTTP_NO_OUTPUT_BUFFER, &len, WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || len == 0) return {};
    std::wstring out(len / sizeof(wchar_t) + 1, L'\0');
    if (!WinHttpQueryHeaders(req, level, name, out.data(), &len, WINHTTP_NO_HEADER_INDEX)) return {};
    out.resize(len / sizeof(wchar_t));
    return out;
}

Diagnostic net_error(const std::string& url, const std::string& what, DWORD code) {
    return make_error(ErrorCode::NetworkError, url_for_messages(url), "The connection failed (" + what + ", error " + std::to_string(code) + ").",
                      "Check your internet connection and try again.");
}

class WinHttpClient final : public IHttpClient {
public:
    WinHttpClient() { session_.h = WinHttpOpen(L"DemonsSoulsModManager/0.1", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0); }

    Status get(const HttpRequest& rq, const HttpCallbacks& cb) override {
        if (!session_.h) return net_error(rq.url, "WinHTTP could not start", GetLastError());
        const std::wstring wurl = widen(rq.url);
        URL_COMPONENTS uc{};
        uc.dwStructSize = sizeof uc;
        uc.dwSchemeLength = uc.dwHostNameLength = uc.dwUrlPathLength = uc.dwExtraInfoLength = DWORD(-1);
        if (!WinHttpCrackUrl(wurl.c_str(), DWORD(wurl.size()), 0, &uc))
            return make_error(ErrorCode::InsecureUrl, url_for_messages(rq.url), "The address is not valid.", "Use a full https:// address.");
        const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
        const std::wstring path = std::wstring(uc.lpszUrlPath, uc.dwUrlPathLength) + std::wstring(uc.lpszExtraInfo, uc.dwExtraInfoLength);
        const bool secure = uc.nScheme == INTERNET_SCHEME_HTTPS;
        Handle con(WinHttpConnect(session_.h, host.c_str(), uc.nPort, 0));
        if (!con.h) return net_error(rq.url, "connect", GetLastError());
        const bool post = rq.method == "POST";
        if (!post && rq.method != "GET") return make_error(ErrorCode::InvalidArgument, url_for_messages(rq.url), "The request method is not supported.", "This is a bug in the application.");
        Handle req(WinHttpOpenRequest(con.h, post ? L"POST" : L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0));
        if (!req.h) return net_error(rq.url, "request", GetLastError());
        const int t = rq.timeout_ms;
        WinHttpSetTimeouts(req.h, t, t, t, t);
        // Never follow a redirect from https to http; never follow one at all with a key in the headers (WinHTTP would
        // send our own headers on to the new address).
        bool keyed = rq.no_redirect;
        for (const auto& h : rq.headers) keyed = keyed || ascii_lower(h.first) == "apikey" || ascii_lower(h.first) == "authorization";
        DWORD policy = keyed ? WINHTTP_OPTION_REDIRECT_POLICY_NEVER : WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
        if (!WinHttpSetOption(req.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof policy) && keyed) return net_error(rq.url, "redirect policy", GetLastError());
        if (rq.range_from) {
            const std::wstring h = L"Range: bytes=" + std::to_wstring(*rq.range_from) + L"-";
            WinHttpAddRequestHeaders(req.h, h.c_str(), DWORD(-1), WINHTTP_ADDREQ_FLAG_ADD);
        }
        if (!rq.if_none_match.empty()) {
            const std::wstring h = L"If-None-Match: " + widen(rq.if_none_match);
            WinHttpAddRequestHeaders(req.h, h.c_str(), DWORD(-1), WINHTTP_ADDREQ_FLAG_ADD);
        }
        for (const auto& [name, value] : rq.headers) {
            if (name.empty() || name.find_first_of("\r\n:") != std::string::npos || value.find_first_of("\r\n") != std::string::npos)
                return make_error(ErrorCode::InsecureUrl, url_for_messages(rq.url), "A request header is not valid.", "This is a bug in the application.");
            const std::wstring h = widen(name) + L": " + widen(value);
            WinHttpAddRequestHeaders(req.h, h.c_str(), DWORD(-1), WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
        }
        const bool sent = post && !rq.body.empty()
                              ? WinHttpSendRequest(req.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, const_cast<char*>(rq.body.data()), DWORD(rq.body.size()), DWORD(rq.body.size()), 0)
                              : WinHttpSendRequest(req.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
        if (!sent) return net_error(rq.url, "send", GetLastError());
        if (!WinHttpReceiveResponse(req.h, nullptr)) return net_error(rq.url, "receive", GetLastError());

        HttpHead head;
        DWORD status = 0, sz = sizeof status;
        WinHttpQueryHeaders(req.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
        head.status = int(status);
        {   // after redirects: a caller that only trusts certain hosts checks this before reading the body
            DWORD len = 0;
            WinHttpQueryOption(req.h, WINHTTP_OPTION_URL, nullptr, &len);
            if (len > 1) {
                std::wstring w(len / sizeof(wchar_t) + 1, L'\0');
                if (WinHttpQueryOption(req.h, WINHTTP_OPTION_URL, w.data(), &len)) {
                    w.resize(wcslen(w.c_str()));
                    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
                    head.final_url.assign(size_t(n), '\0');
                    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), head.final_url.data(), n, nullptr, nullptr);
                }
            }
        }
        const std::wstring cl = query_header(req.h, WINHTTP_QUERY_CONTENT_LENGTH);
        if (!cl.empty()) head.content_length = _wcstoui64(cl.c_str(), nullptr, 10);
        head.total_length = head.content_length;
        const std::wstring cr = query_header(req.h, WINHTTP_QUERY_CUSTOM, L"Content-Range");  // "bytes 100-199/200"
        if (!cr.empty()) {
            const auto sp = cr.find(L' '), dash = cr.find(L'-'), slash = cr.find(L'/');
            if (sp != std::wstring::npos && dash != std::wstring::npos && slash != std::wstring::npos) {
                head.range_start = _wcstoui64(cr.c_str() + sp + 1, nullptr, 10);
                if (cr[slash + 1] != L'*') head.total_length = _wcstoui64(cr.c_str() + slash + 1, nullptr, 10);
            }
        }
        const std::wstring et = query_header(req.h, WINHTTP_QUERY_ETAG);
        if (!et.empty()) {
            const int n = WideCharToMultiByte(CP_UTF8, 0, et.data(), int(et.size()), nullptr, 0, nullptr, nullptr);
            head.etag.assign(size_t(n), '\0');
            WideCharToMultiByte(CP_UTF8, 0, et.data(), int(et.size()), head.etag.data(), n, nullptr, nullptr);
        }
        // every response header, lower-cased names ("x-rl-hourly-remaining: 96")
        {
            const std::wstring raw = query_header(req.h, WINHTTP_QUERY_RAW_HEADERS_CRLF);
            size_t pos = 0;
            while (pos < raw.size()) {
                size_t end = raw.find(L"\r\n", pos);
                if (end == std::wstring::npos) end = raw.size();
                const std::wstring line = raw.substr(pos, end - pos);
                pos = end + 2;
                const size_t colon = line.find(L':');
                if (colon == std::wstring::npos || colon == 0) continue;
                auto narrow = [](const std::wstring& w) {
                    if (w.empty()) return std::string();
                    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
                    std::string o(size_t(n), '\0');
                    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), o.data(), n, nullptr, nullptr);
                    return o;
                };
                std::string name = narrow(line.substr(0, colon)), value = narrow(line.substr(colon + 1));
                for (char& c : name) c = char(std::tolower((unsigned char)c));
                while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.erase(value.begin());
                head.headers.emplace_back(std::move(name), std::move(value));
            }
        }
        if (cb.on_head && !cb.on_head(head)) return ok_status();

        uint64_t received = 0;
        std::vector<char> buf(64 * 1024);
        for (;;) {
            DWORD got = 0;
            if (!WinHttpReadData(req.h, buf.data(), DWORD(buf.size()), &got)) {
                const DWORD e = GetLastError();
                return make_error(ErrorCode::NetworkError, url_for_messages(rq.url), "The connection was lost while downloading (error " + std::to_string(e) + ").",
                                  "Check your internet connection; the download can be resumed.");
            }
            if (got == 0) break;
            received += got;
            if (cb.on_data && !cb.on_data(buf.data(), got)) return ok_status();
        }
        if (head.content_length && received < *head.content_length)
            return make_error(ErrorCode::NetworkError, url_for_messages(rq.url), "The download ended early (" + std::to_string(received) + " of " + std::to_string(*head.content_length) + " bytes).",
                              "The download can be resumed.");
        return ok_status();
    }

private:
    Handle session_;
};

}  // namespace

std::unique_ptr<IHttpClient> make_default_http_client() { return std::make_unique<WinHttpClient>(); }

}  // namespace desmm

#endif  // _WIN32
