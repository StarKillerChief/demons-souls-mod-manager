// SPDX-License-Identifier: MIT
// WinHTTP implementation of IWebSocket (Windows 8 and later). Used only by the browser sign-in (SSO), which stays off until
// Nexus issues the application's slug, so this code has not talked to Nexus's real server yet: it is checked against a mock
// socket in the tests (see docs/nexus.md).
#include "desmm/nexus.hpp"

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <winhttp.h>

namespace desmm {
namespace {

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

class WinHttpSocket final : public IWebSocket {
public:
    ~WinHttpSocket() override {
        if (ws_) {
            WinHttpWebSocketClose(ws_, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr, 0);
            WinHttpCloseHandle(ws_);
        }
        if (req_) WinHttpCloseHandle(req_);
        if (con_) WinHttpCloseHandle(con_);
        if (session_) WinHttpCloseHandle(session_);
    }

    Status connect(const std::string& url) override {
        if (url != "wss://sso.nexusmods.com") return make_error(ErrorCode::InsecureUrl, url.substr(0, 80), "Only Nexus's sign-in server may be used here.", "");
        session_ = WinHttpOpen(L"DemonsSoulsModManager/0.4", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!session_) return fail("start");
        con_ = WinHttpConnect(session_, L"sso.nexusmods.com", INTERNET_DEFAULT_HTTPS_PORT, 0);
        if (!con_) return fail("connect");
        req_ = WinHttpOpenRequest(con_, L"GET", L"/", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (!req_) return fail("request");
        if (!WinHttpSetOption(req_, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0)) return fail("upgrade");
        if (!WinHttpSendRequest(req_, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) return fail("send");
        if (!WinHttpReceiveResponse(req_, nullptr)) return fail("receive");
        ws_ = WinHttpWebSocketCompleteUpgrade(req_, 0);
        if (!ws_) return fail("upgrade");
        WinHttpCloseHandle(req_);
        req_ = nullptr;
        DWORD t = 1000;   // a receive waits one second at most, so the caller can poll for cancel
        WinHttpSetOption(ws_, WINHTTP_OPTION_RECEIVE_TIMEOUT, &t, sizeof t);
        return ok_status();
    }

    Status send(const std::string& text) override {
        if (!ws_) return fail("send");
        if (WinHttpWebSocketSend(ws_, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, const_cast<char*>(text.data()), DWORD(text.size())) != ERROR_SUCCESS) return fail("send");
        return ok_status();
    }

    Result<std::string> receive(int) override {
        if (!ws_) return fail("receive");
        std::string msg;
        char buf[4096];
        for (;;) {
            DWORD got = 0;
            WINHTTP_WEB_SOCKET_BUFFER_TYPE type{};
            const DWORD rc = WinHttpWebSocketReceive(ws_, buf, sizeof buf, &got, &type);
            if (rc == ERROR_WINHTTP_TIMEOUT) return std::string();
            if (rc != ERROR_SUCCESS || type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) return fail("receive");
            msg.append(buf, got);
            if (msg.size() > (64u << 10)) return fail("receive");
            if (type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE) return msg;
        }
    }

private:
    Diagnostic fail(const char* what) const {
        return make_error(ErrorCode::NetworkError, "nexus", std::string("The connection to Nexus's sign-in server failed (") + what + ").", "Check your internet connection and try again.");
    }
    HINTERNET session_ = nullptr, con_ = nullptr, req_ = nullptr, ws_ = nullptr;
};

}  // namespace

std::unique_ptr<IWebSocket> make_default_websocket() { return std::make_unique<WinHttpSocket>(); }

}  // namespace desmm

#else

namespace desmm {
std::unique_ptr<IWebSocket> make_default_websocket() { return nullptr; }
}  // namespace desmm

#endif
