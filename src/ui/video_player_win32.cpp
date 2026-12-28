// SPDX-License-Identifier: MIT
// See video_player.hpp. One WebView2 control inside the program's window, showing one page of ours that holds YouTube's official
// embedded player (its iframe API, spoken through postMessage). Nothing is kept: the browser runs in its private mode, in a folder
// apart from the Nexus window's sign-in. No downloads, no permissions, no other site, no second window.
#include "ui/video_player.hpp"

#include <fstream>

#include "desmm/media.hpp"
#include "ui/nexus_window_guard.hpp"

#if defined(_WIN32) && defined(DESMM_HAVE_WEBVIEW2)
#include <windows.h>
#include <wrl.h>

#include "WebView2.h"
#include "WebView2EnvironmentOptions.h"
#include "ui/nexus_chrome.hpp"
#include "ui/nexus_window_win32.hpp"
#endif

namespace desmm::ui {
namespace {

// A reserved name (RFC 2606) that only exists inside the control: YouTube asks an embedding page to say who it is.
constexpr char kHost[] = "https://mod-manager.example/";

std::string https_host(const std::string& url) {
    if (url.compare(0, 8, "https://") != 0) return {};
    const std::string rest = url.substr(8, url.find_first_of("/?#", 8) == std::string::npos ? std::string::npos : url.find_first_of("/?#", 8) - 8);
    if (rest.find('@') != std::string::npos || rest.find(':') != std::string::npos || rest.find('\\') != std::string::npos) return {};
    std::string h;
    for (char c : rest) h += char(c >= 'A' && c <= 'Z' ? c + 32 : c);
    return h;
}

bool is_or_under(const std::string& host, const std::string& base) {
    return host == base || (host.size() > base.size() + 1 && host.compare(host.size() - base.size() - 1, base.size() + 1, "." + base) == 0);
}

}  // namespace

bool video_frame_allowed(const std::string& url) {
    if (url == "about:blank") return true;
    const std::string h = https_host(url);
    return is_or_under(h, "youtube-nocookie.com") || is_or_under(h, "youtube.com");
}

bool video_link_allowed(const std::string& url) {
    const std::string h = https_host(url);
    return is_or_under(h, "youtube.com") || h == "youtu.be";
}

bool video_refused_by_owner(const std::string& why) { return why == "youtube: error 101" || why == "youtube: error 150"; }

std::string video_page_html(const std::string& id, bool muted) {
    if (!valid_youtube_id(id)) return {};
    // the player answers through messages; the window reads what matters from this page's title
    return "<!doctype html><meta charset=\"utf-8\"><meta name=\"referrer\" content=\"strict-origin-when-cross-origin\"><title>loading</title>"
           "<style>html,body{margin:0;height:100%;background:#000;overflow:hidden}iframe{border:0;width:100%;height:100%}</style>"
           "<iframe id=\"p\" allow=\"autoplay; encrypted-media; fullscreen\" referrerpolicy=\"strict-origin-when-cross-origin\" src=\"https://www.youtube-nocookie.com/embed/" + id +
           "?autoplay=1&enablejsapi=1&playsinline=1&rel=0" + (muted ? "&mute=1" : "") + "&origin=https://mod-manager.example\"></iframe>"
           "<script>var f=document.getElementById('p'),st=-1,o='https://www.youtube-nocookie.com';"
           "function say(m){f.contentWindow.postMessage(JSON.stringify(m),o)}"
           "f.onload=function(){say({event:'listening',id:1,channel:'widget'})};"
           // the window never runs a script in a page: a new #number in the address is how it asks for play / pause
           "addEventListener('hashchange',function(){say({event:'command',func:st==1?'pauseVideo':'playVideo',args:[]})});"
           "addEventListener('message',function(e){if(e.origin!=o)return;var d;try{d=JSON.parse(e.data)}catch(x){return}"
           "if(d.event=='onError')document.title='error '+(+d.info);"
           "var i=d.info&&d.info.playerState;if(d.event=='onStateChange')i=d.info;"
           "if(typeof i=='number'){st=i;if(document.title.indexOf('error')){if(i==1)document.title='playing';if(i==2)document.title='paused'}}});</script>";
}

#if !defined(_WIN32) || !defined(DESMM_HAVE_WEBVIEW2)

std::unique_ptr<IVideoPlayer> make_video_player(void*, const std::filesystem::path&, const std::string&, VideoEvents, std::function<void(const std::string&)>, bool) { return nullptr; }

#else

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {

std::string taken(LPWSTR s) {
    std::string out = narrow(s);
    if (s) CoTaskMemFree(s);
    return out;
}

struct Video : std::enable_shared_from_this<Video> {
    HWND parent = nullptr, host = nullptr;
    VideoEvents ev;
    std::function<void(const std::string&)> log;
    std::filesystem::path dir;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> web;
    RECT box{};
    bool dead = false;

    void fail(const std::string& why) {
        if (dead) return;
        if (log) log(why);
        if (ev.failed) ev.failed(why);
    }

    void end() {
        if (dead) return;
        dead = true;
        web.Reset();
        if (controller) controller->Close();
        controller.Reset();
        if (host) DestroyWindow(host);
        host = nullptr;
        SetFocus(parent);   // the keyboard goes back to the program
    }

    void place(const RECT& r) {
        box = r;
        if (host) SetWindowPos(host, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
        if (controller) controller->put_Bounds({0, 0, r.right - r.left, r.bottom - r.top});
    }

    bool wire() {
        std::weak_ptr<Video> weak = weak_from_this();
        EventRegistrationToken t{};
        ComPtr<ICoreWebView2Settings> set;
        web->get_Settings(&set);
        if (!set || FAILED(set->put_AreHostObjectsAllowed(FALSE)) || FAILED(set->put_IsWebMessageEnabled(FALSE)) || FAILED(set->put_AreDefaultContextMenusEnabled(FALSE))) return false;
        set->put_AreDevToolsEnabled(FALSE);
        set->put_IsStatusBarEnabled(FALSE);
        set->put_AreDefaultScriptDialogsEnabled(FALSE);
        ComPtr<ICoreWebView2_3> web3;
        if (FAILED(web.As(&web3)) || FAILED(web3->SetVirtualHostNameToFolderMapping(L"mod-manager.example", dir.c_str(), COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY))) return false;
        ComPtr<ICoreWebView2_4> web4;
        if (FAILED(web.As(&web4))) return false;
        web4->add_DownloadStarting(Callback<ICoreWebView2DownloadStartingEventHandler>([](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* a) -> HRESULT { return a->put_Cancel(TRUE); }).Get(), &t);
        web->add_PermissionRequested(Callback<ICoreWebView2PermissionRequestedEventHandler>([](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* a) -> HRESULT {
                                         return a->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
                                     }).Get(), &t);
        web->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>([](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) -> HRESULT {
                                        LPWSTR s = nullptr;
                                        a->get_Uri(&s);
                                        const std::string url = taken(s);
                                        if (url.substr(0, url.find('#')) != std::string(kHost) + "player.html") a->put_Cancel(TRUE);   // the page never leaves ours
                                        return S_OK;
                                    }).Get(), &t);
        web->add_FrameNavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>([](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) -> HRESULT {
                                             LPWSTR s = nullptr;
                                             a->get_Uri(&s);
                                             if (!video_frame_allowed(taken(s))) a->put_Cancel(TRUE);
                                             return S_OK;
                                         }).Get(), &t);
        web->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>([weak](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT {
                                        a->put_Handled(TRUE);
                                        BOOL gesture = FALSE;
                                        a->get_IsUserInitiated(&gesture);
                                        LPWSTR s = nullptr;
                                        a->get_Uri(&s);
                                        const std::string url = taken(s);
                                        if (auto p = weak.lock(); p && !p->dead && gesture && video_link_allowed(url) && p->ev.open_external) p->ev.open_external(url);
                                        return S_OK;
                                    }).Get(), &t);
        ComPtr<ICoreWebView2_18> web18;
        if (SUCCEEDED(web.As(&web18)))
            web18->add_LaunchingExternalUriScheme(Callback<ICoreWebView2LaunchingExternalUriSchemeEventHandler>([](ICoreWebView2*, ICoreWebView2LaunchingExternalUriSchemeEventArgs* a) -> HRESULT {
                                                      return a->put_Cancel(TRUE);
                                                  }).Get(), &t);
        web->add_DocumentTitleChanged(Callback<ICoreWebView2DocumentTitleChangedEventHandler>([weak](ICoreWebView2* v, IUnknown*) -> HRESULT {
                                          LPWSTR s = nullptr;
                                          v->get_DocumentTitle(&s);
                                          const std::string title = taken(s);
                                          auto p = weak.lock();
                                          if (!p || p->dead) return S_OK;
                                          if (title.compare(0, 5, "error") == 0) p->fail("youtube: " + title);
                                          else if ((title == "playing" || title == "paused") && p->log) p->log(title);
                                          return S_OK;
                                      }).Get(), &t);
        web->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>([weak](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs*) -> HRESULT {
                                   if (auto p = weak.lock()) p->fail("the browser stopped");
                                   return S_OK;
                               }).Get(), &t);
        controller->add_AcceleratorKeyPressed(Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>([weak](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* a) -> HRESULT {
                                                  COREWEBVIEW2_KEY_EVENT_KIND kind{};
                                                  UINT key = 0;
                                                  a->get_KeyEventKind(&kind);
                                                  a->get_VirtualKey(&key);
                                                  if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN || key != VK_ESCAPE) return S_OK;
                                                  a->put_Handled(TRUE);
                                                  if (auto p = weak.lock(); p && !p->dead && p->ev.closed) p->ev.closed();
                                                  return S_OK;
                                              }).Get(), &t);
        return true;
    }

    void ready(ICoreWebView2Controller* c) {
        controller = c;
        if (FAILED(c->get_CoreWebView2(&web)) || !web) return fail("the browser did not start");
        if (!webview_process_signed(web.Get())) return fail("the browser that started is not signed by Microsoft");
        if (!wire()) return fail("this WebView2 is too old");
        place(box);
        if (FAILED(web->Navigate(L"https://mod-manager.example/player.html"))) fail("the page could not be asked for");
    }

    bool start() {
        auto options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
        options->put_AdditionalBrowserArguments(L"--autoplay-policy=no-user-gesture-required");   // the player already pressed "play"
        std::weak_ptr<Video> weak = weak_from_this();
        const std::filesystem::path profile = dir.parent_path() / "video-browser";
        const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
            nullptr, profile.c_str(), options.Get(),
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([weak](HRESULT h, ICoreWebView2Environment* env) -> HRESULT {
                auto p = weak.lock();
                if (!p || p->dead) return S_OK;
                ComPtr<ICoreWebView2Environment10> env10;
                ComPtr<ICoreWebView2ControllerOptions> co;
                if (FAILED(h) || !env || FAILED(env->QueryInterface(IID_PPV_ARGS(&env10))) || FAILED(env10->CreateCoreWebView2ControllerOptions(&co)) || FAILED(co->put_IsInPrivateModeEnabled(TRUE))) {
                    p->fail("the browser did not start");
                    return S_OK;
                }
                const HRESULT made = env10->CreateCoreWebView2ControllerWithOptions(
                    p->host, co.Get(), Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([weak](HRESULT h2, ICoreWebView2Controller* c) -> HRESULT {
                                           auto q = weak.lock();
                                           if (!q || q->dead) {
                                               if (c) c->Close();
                                               return S_OK;
                                           }
                                           if (FAILED(h2) || !c) q->fail("the browser did not start");
                                           else q->ready(c);
                                           return S_OK;
                                       }).Get());
                if (FAILED(made)) p->fail("the browser did not start");
                return S_OK;
            }).Get());
        return SUCCEEDED(hr);
    }
};

class WebVideo final : public IVideoPlayer {
public:
    explicit WebVideo(std::shared_ptr<Video> v) : v_(std::move(v)) {}
    ~WebVideo() override { v_->end(); }
    void set_bounds(int x, int y, int w, int h) override { v_->place({x, y, x + w, y + h}); }
    void toggle_pause() override {
        if (v_->web) v_->web->Navigate((L"https://mod-manager.example/player.html#" + std::to_wstring(++asked_)).c_str());
    }

private:
    std::shared_ptr<Video> v_;
    int asked_ = 0;
};

}  // namespace

std::unique_ptr<IVideoPlayer> make_video_player(void* parent, const std::filesystem::path& dir, const std::string& id, VideoEvents events, std::function<void(const std::string&)> log, bool muted) {
    const std::string page = video_page_html(id, muted);
    if (!parent || page.empty()) return nullptr;
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (com == RPC_E_CHANGED_MODE || !webview_runtime_available({})) return nullptr;
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (const std::string why = webview_refusal(system_webview_probe(dir.parent_path() / "video-browser", {})); !why.empty()) {
        if (log) log("not started: " + why);
        return nullptr;
    }
    {
        std::ofstream f(dir / "player.html", std::ios::binary | std::ios::trunc);
        f << page;
        if (!f) return nullptr;
    }
    auto v = std::make_shared<Video>();
    v->parent = static_cast<HWND>(parent);
    v->ev = std::move(events);
    v->log = std::move(log);
    v->dir = std::filesystem::path(dir).make_preferred();
    v->host = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 1, 1, v->parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (!v->host) return nullptr;
    auto out = std::make_unique<WebVideo>(v);
    if (!v->start()) return nullptr;
    return out;
}

#endif

}  // namespace desmm::ui
