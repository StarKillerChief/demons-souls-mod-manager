// SPDX-License-Identifier: MIT
// See nexus_window_win32.hpp. Only native WebView2 events are used: navigation, source, new window, download, process.
#include "ui/nexus_window_win32.hpp"

#include <algorithm>
#include <cmath>
#include <system_error>

#include "desmm/browser_profile.hpp"
#include "ui/nexus_window_guard.hpp"

#ifdef _WIN32
#include "ui/nexus_chrome.hpp"
#ifdef DESMM_HAVE_WEBVIEW2
#include <dwmapi.h>
#include <shellapi.h>
#include <wrl.h>

#include "WebView2.h"
#endif
#endif

namespace desmm::ui {

bool clear_nexus_profile(const std::filesystem::path& profile_dir) { return forget_browser_profile(profile_dir); }

#if !defined(_WIN32) || !defined(DESMM_HAVE_WEBVIEW2)

std::unique_ptr<INexusWindow> make_webview_window(INexusWindowEvents&, NexusWindowOptions) { return nullptr; }
bool webview_runtime_available(const std::wstring&) { return false; }

}  // namespace desmm::ui

#else

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

bool webview_runtime_available(const std::wstring& runtime_folder) {
    LPWSTR version = nullptr;
    const HRESULT hr = GetAvailableCoreWebView2BrowserVersionString(runtime_folder.empty() ? nullptr : runtime_folder.c_str(), &version);
    const bool ok = SUCCEEDED(hr) && version && *version;
    if (version) CoTaskMemFree(version);
    return ok;
}

// The browser process that really runs, before any page is asked of it.
bool webview_process_signed(ICoreWebView2* web) {
    UINT32 id = 0;
    if (FAILED(web->get_BrowserProcessId(&id)) || !id) return false;
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
    if (!process) return false;
    std::wstring path(32768, L'\0');
    DWORD size = DWORD(path.size());
    const bool known = QueryFullProcessImageNameW(process, 0, path.data(), &size);
    CloseHandle(process);
    if (!known) return false;
    path.resize(size);
    return signed_by_microsoft(path);
}

namespace {

constexpr UINT kDie = WM_APP + 1;
constexpr const wchar_t* kClass = kNexusWindowClass;
constexpr const wchar_t* kCardClass = L"DesmmNexusCard";
constexpr UINT_PTR kCard = 2;      // the timer of the card over the page
constexpr ULONGLONG kCardShown = 3000, kCardFade = 350;
constexpr UINT_PTR kPointer = 1;   // the timer that moves the pointer while a stick is pushed
enum { kBack = 101, kReload = 102, kOpen = 103, kClose = 104, kKeep = 105, kStop = 106 };

std::string take(LPWSTR s) {
    std::string out = narrow(s);
    if (s) CoTaskMemFree(s);
    return out;
}

// One window and its page. Callbacks of WebView2 hold a weak reference, so a late one does nothing.
struct Page : std::enable_shared_from_this<Page> {
    Page(INexusWindowEvents& e, const NexusWindowOptions& o) : ev(e), opt(o), chrome(o.fonts_dir) {}
    ~Page() { destroy(); }

    INexusWindowEvents& ev;
    NexusWindowOptions opt;
    Chrome chrome;
    NexusView view;
    HWND hwnd = nullptr;
    HWND buttons[Chrome::kCount] = {};
    WNDPROC button_proc = nullptr;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> web;
    ComPtr<ICoreWebView2DownloadOperation> download;
    std::string pending, current, address;   // asked for before the page existed; the last page asked for; what is shown
    bool dead = false;
    UINT64 download_nav = 0, main_nav = 0;
    // the controller
    std::string pad;
    bool can_back = false;
    bool pad_options = false, mouse_held = false, ticking = false;
    float stick_x = 0, stick_y = 0, scroll_y = 0, dpad_y = 0, left_x = 0, left_y = 0, left_wheel = 0;
    ULONGLONG last_tick = 0;
    HWND card = nullptr;       // how the controller points and clicks: over the page for a moment each time the window opens
    bool card_seen = false;
    ULONGLONG card_since = 0;
    int ask_at = 0;            // in the question: 0 go on, 1 stop
    bool ask_moved = false;    // the stick has to come back before it moves the choice again

    void log(const std::string& line) const {
        if (opt.log) opt.log(line);
    }
    NavVerdict verdict(const std::string& url, bool gesture) const { return opt.policy ? opt.policy(url, gesture) : nexus_navigation_verdict(url, gesture); }
    bool may_download(const std::string& url) const { return opt.download_allowed ? opt.download_allowed(url) : nexus_download_allowed(url); }
    void fail(const std::string& why) {
        if (!dead) ev.on_failed(why);
    }

    /// The program is in front again, with the keyboard: hiding a window alone leaves it to Windows who comes next, and a
    /// controller is only listened to in the window in front. Nothing is taken from another program.
    void give_back() {
        const HWND owner = static_cast<HWND>(opt.owner);
        if (!owner || opt.off_screen || !hwnd || GetForegroundWindow() != hwnd) return;
        SetForegroundWindow(owner);
        SetFocus(owner);
    }

    // The card never takes the keyboard, a click or the pointer: Windows looks through it.
    void show_card() {
        if (card_seen || pad.empty() || !hwnd || opt.off_screen || view.asking() || view.card_move.empty()) return;
        static const ATOM atom = [] {
            WNDCLASSEXW c{};
            c.cbSize = sizeof c;
            c.lpfnWndProc = [](HWND h, UINT m, WPARAM w, LPARAM l) -> LRESULT {
                if (m != WM_PAINT) return DefWindowProcW(h, m, w, l);
                PAINTSTRUCT ps{};
                const HDC dc = BeginPaint(h, &ps);
                RECT r{};
                GetClientRect(h, &r);
                if (const auto* p = reinterpret_cast<Page*>(GetWindowLongPtrW(h, GWLP_USERDATA))) p->chrome.paint_card(dc, r, p->view);
                EndPaint(h, &ps);
                return 0;
            };
            c.hInstance = GetModuleHandleW(nullptr);
            c.lpszClassName = kCardClass;
            return RegisterClassExW(&c);
        }();
        if (!atom) return;
        card_seen = true;
        card = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kCardClass, L"", WS_POPUP, 0, 0, 0, 0, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!card) return;
        SetWindowLongPtrW(card, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        SetLayeredWindowAttributes(card, 0, kCardAlpha, LWA_ALPHA);
        card_since = GetTickCount64();
        place_card();
        SetTimer(hwnd, kCard, 30, nullptr);
    }

    void place_card() {
        if (!card) return;
        const Chrome::Layout l = current_layout();
        const HDC dc = GetDC(card);
        const SIZE sz = chrome.card_size(dc, view);
        ReleaseDC(card, dc);
        POINT at{(l.page.left + l.page.right - sz.cx) / 2, (l.page.top + l.page.bottom - sz.cy) / 2};
        ClientToScreen(hwnd, &at);
        SetWindowPos(card, nullptr, at.x, at.y, sz.cx, sz.cy, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        InvalidateRect(card, nullptr, FALSE);
    }

    void card_tick() {
        const ULONGLONG t = GetTickCount64() - card_since;
        if (!card || view.asking() || t >= kCardShown + kCardFade) return drop_card();
        if (t > kCardShown) SetLayeredWindowAttributes(card, 0, BYTE(kCardAlpha - ULONGLONG(kCardAlpha) * (t - kCardShown) / kCardFade), LWA_ALPHA);
    }

    void drop_card() {
        if (hwnd) KillTimer(hwnd, kCard);
        if (!card) return;
        SetWindowLongPtrW(card, GWLP_USERDATA, 0);
        DestroyWindow(card);
        card = nullptr;
    }

    void destroy() {
        dead = true;
        drop_card();
        release_mouse();
        if (download) download->Cancel();
        download.Reset();
        web.Reset();
        if (controller) controller->Close();
        controller.Reset();
        if (hwnd) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            DestroyWindow(hwnd);
            hwnd = nullptr;
        }
    }

    Chrome::Layout current_layout() const {
        RECT r{};
        GetClientRect(hwnd, &r);
        HDC dc = GetDC(hwnd);
        const Chrome::Layout l = chrome.layout(dc, view, r.right, r.bottom);
        ReleaseDC(hwnd, dc);
        return l;
    }

    void arrange() {
        if (!hwnd) return;
        const Chrome::Layout l = current_layout();
        const RECT* rects[Chrome::kCount] = {&l.back, &l.reload, &l.open, &l.close, &l.keep, &l.stop};
        for (int i = 0; i < Chrome::kCount; ++i) {
            if (!buttons[i]) continue;
            MoveWindow(buttons[i], rects[i]->left, rects[i]->top, rects[i]->right - rects[i]->left, rects[i]->bottom - rects[i]->top, TRUE);
            ShowWindow(buttons[i], (i >= 4) == view.asking() ? SW_SHOWNA : SW_HIDE);
        }
        if (controller) controller->put_Bounds(l.page);
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    /// The question takes the page's place; the page goes on behind it (and so does the download).
    void ask_changed() {
        const bool on = view.asking();
        if (controller) controller->put_IsVisible(on ? FALSE : TRUE);
        release_mouse();
        stick_x = stick_y = scroll_y = dpad_y = 0;
        if (on) ask_moved = true, choose(0);
        else if (!opt.off_screen) {
            SetFocus(hwnd);
            if (controller) controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
        }
    }

    void choose(int at) {
        ask_at = at;
        if (!opt.off_screen) SetFocus(buttons[4 + at]);
        for (int i = 4; i < 6; ++i) InvalidateRect(buttons[i], nullptr, FALSE);
    }

    void apply(const NexusView& v) {
        const bool asked = view.asking();
        view = v;
        view.pad = pad;
        view.pad_options = pad_options;
        view.can_back = can_back;
        if (!hwnd) return;
        SetWindowTextW(hwnd, widen(v.title).c_str());
        const std::string* labels[Chrome::kCount] = {&v.back, &v.reload, &v.open_browser, &v.close, &v.ask_keep, &v.ask_stop};
        for (int i = 0; i < Chrome::kCount; ++i) SetWindowTextW(buttons[i], widen(*labels[i]).c_str());   // the accessible names too
        arrange();
        if (view.asking()) drop_card();
        if (asked != view.asking()) ask_changed();
    }

    void navigate(const std::string& url) {
        current = url;
        if (!web) {
            pending = url;
            return;
        }
        if (FAILED(web->Navigate(widen(url).c_str()))) fail("the page could not be asked for");
    }

    // --- the controller: the player's own pointer, mouse button and wheel. Nothing here knows what the page shows. ---

    bool in_front() const { return hwnd && !opt.off_screen && GetForegroundWindow() == hwnd; }

    static void send_mouse(DWORD flags, DWORD data = 0) {
        INPUT in{};
        in.type = INPUT_MOUSE;
        in.mi.dwFlags = flags;
        in.mi.mouseData = data;
        SendInput(1, &in, sizeof in);
    }

    static DWORD main_button(bool down) {   // the button Windows takes for the main one, for a left-handed mouse too
        if (GetSystemMetrics(SM_SWAPBUTTON)) return down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
        return down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    }

    void release_mouse() {
        if (!mouse_held) return;
        mouse_held = false;
        send_mouse(main_button(false));
    }

    /// The pointer is over this window; when it was elsewhere it is brought to the middle of the page first.
    bool pointer_here() {
        POINT at{};
        GetCursorPos(&at);
        const HWND under = WindowFromPoint(at);
        if (under && GetAncestor(under, GA_ROOT) == hwnd) return true;
        const Chrome::Layout l = current_layout();
        POINT mid{(l.page.left + l.page.right) / 2, (l.page.top + l.page.bottom) / 2};
        ClientToScreen(hwnd, &mid);
        SetCursorPos(mid.x, mid.y);
        return false;
    }

    void note_pad(PadFamily f) {
        const std::string now = f == PadFamily::Xbox || f == PadFamily::Nintendo ? "xbox" : "ps";
        const bool options = f == PadFamily::PS4 || f == PadFamily::PS5;
        if (now == pad && options == pad_options) return;
        pad = now;
        pad_options = options;
        apply(NexusView(view));
        if (card) place_card();
        else show_card();   // the window was opened with the mouse
    }

    void pad_button(PadButton b, bool down, PadFamily f) {
        if (dead) return;
        if (down) note_pad(f);
        if (view.asking()) {
            if (!down) return;
            if (b == PadButton::DpadLeft || b == PadButton::DpadRight || b == PadButton::DpadUp || b == PadButton::DpadDown) return choose(b == PadButton::DpadRight || b == PadButton::DpadDown);
            const int id = b == PadButton::East ? kKeep : b == PadButton::South ? kKeep + ask_at : 0;
            if (id) PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), 0);
            return;
        }
        if (b == PadButton::South) {
            if (!down) return release_mouse();
            if (in_front() && pointer_here() && !mouse_held) {
                mouse_held = true;
                send_mouse(main_button(true));
            }
            return;
        }
        if (b == PadButton::DpadUp || b == PadButton::DpadDown) {
            dpad_y = !down ? 0.f : b == PadButton::DpadUp ? -0.7f : 0.7f;
            return run_pointer();
        }
        if (!down) return;
        const int id = b == PadButton::East ? kClose : b == PadButton::West ? kReload : b == PadButton::North ? kOpen : 0;
        if (id) PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), 0);   // from the message loop, as a click on it
    }

    void pad_axis(PadAxis a, float v, PadFamily f) {
        if (dead) return;
        if (std::abs(v) > 0.5f) note_pad(f);
        if (view.asking()) {
            if (a != PadAxis::LeftX) return;
            if (std::abs(v) < 0.3f) ask_moved = false;
            else if (std::abs(v) > 0.6f && !ask_moved) ask_moved = true, choose(v > 0);
            return;
        }
        if (a == PadAxis::LeftX) stick_x = v;
        else if (a == PadAxis::LeftY) stick_y = v;
        else if (a == PadAxis::RightY) scroll_y = v;
        else return;
        run_pointer();
    }

    bool pushed() const { return std::hypot(stick_x, stick_y) > 0.16f || std::abs(scroll_y) > 0.16f || dpad_y != 0; }

    void run_pointer() {
        if (ticking || !hwnd || !pushed()) return;
        ticking = true;
        last_tick = GetTickCount64();
        left_x = left_y = left_wheel = 0;
        SetTimer(hwnd, kPointer, USER_TIMER_MINIMUM, nullptr);
    }

    void pointer_tick() {
        if (!pushed()) {
            KillTimer(hwnd, kPointer);
            ticking = false;
            return;
        }
        const ULONGLONG now = GetTickCount64();
        const float dt = std::min(0.05f, float(now - last_tick) / 1000.f);
        last_tick = now;
        if (!in_front()) return;
        float vx = 0, vy = 0;
        pointer_speed(stick_x, stick_y, vx, vy);
        if (vx != 0 || vy != 0) {
            const float unit = float(chrome.px(100)) / 100.f;
            left_x += vx * unit * dt;
            left_y += vy * unit * dt;
            const int mx = int(left_x), my = int(left_y);
            left_x -= float(mx);
            left_y -= float(my);
            if (mx || my) {
                POINT at{};
                GetCursorPos(&at);
                RECT r{};
                GetClientRect(hwnd, &r);
                POINT o{0, 0};
                ClientToScreen(hwnd, &o);
                const long left = o.x, top = o.y;
                SetCursorPos(std::clamp(long(at.x) + mx, left, std::max(left, left + r.right - 1)), std::clamp(long(at.y) + my, top, std::max(top, top + r.bottom - 1)));
            }
        }
        float none = 0, wheel = 0;
        pointer_speed(0, dpad_y != 0 ? dpad_y : scroll_y, none, wheel);
        if (wheel != 0 && pointer_here()) {
            left_wheel -= wheel * dt * 1.2f;   // a notch of the wheel is 120
            const int step = int(left_wheel);
            left_wheel -= float(step);
            if (step) send_mouse(MOUSEEVENTF_WHEEL, DWORD(step));
        }
    }

    // Tab order: Back, Reload, the page, Open in my browser, Close.
    void focus_step(int from, bool back) {
        const int order[5] = {0, 1, -1, 2, 3};
        int at = 0;
        for (int i = 0; i < 5; ++i)
            if (order[i] == from) at = i;
        at = (at + (back ? 4 : 1)) % 5;
        if (order[at] >= 0) SetFocus(buttons[order[at]]);
        else if (controller) controller->MoveFocus(back ? COREWEBVIEW2_MOVE_FOCUS_REASON_PREVIOUS : COREWEBVIEW2_MOVE_FOCUS_REASON_NEXT);
        else SetFocus(buttons[order[(at + (back ? 4 : 1)) % 5]]);
    }

    void command(int id) {
        if (dead) return;
        if (id == kBack && web) {
            BOOL can = FALSE;
            web->get_CanGoBack(&can);
            if (can) web->GoBack();
        } else if (id == kReload && web) {
            web->Reload();
        } else if (id == kOpen) {
            ev.on_open_in_browser();
        } else if (id == kClose) {
            ev.on_close();
        } else if (id == kKeep || id == kStop) {
            ev.on_ask(id == kStop);
        }
    }

    void on_download(ICoreWebView2DownloadStartingEventArgs* args) {
        args->put_Handled(TRUE);   // no browser download bar or dialog of its own
        ComPtr<ICoreWebView2DownloadOperation> op;
        args->get_DownloadOperation(&op);
        if (!op || dead) {
            args->put_Cancel(TRUE);
            return;
        }
        LPWSTR s = nullptr;
        op->get_Uri(&s);
        const std::string url = take(s);
        s = nullptr;
        op->get_ContentDisposition(&s);
        const std::string disposition = take(s);
        INT64 total = -1;
        op->get_TotalBytesToReceive(&total);
        std::filesystem::path target;
        if (!may_download(url)) {
            log("download from another site cancelled " + redact_address(url));
            args->put_Cancel(TRUE);
            return;
        }
        const bool wanted = ev.on_download_start(url, disposition, total, &target);
        const std::filesystem::path native = std::filesystem::path(target).make_preferred();   // the runtime refuses '/'
        if (!wanted || FAILED(args->put_ResultFilePath(native.c_str()))) {
            args->put_Cancel(TRUE);
            return;
        }
        download = op;
        std::weak_ptr<Page> weak = weak_from_this();
        EventRegistrationToken t{};
        op->add_BytesReceivedChanged(Callback<ICoreWebView2BytesReceivedChangedEventHandler>([weak](ICoreWebView2DownloadOperation* o, IUnknown*) -> HRESULT {
                                         if (auto p = weak.lock(); p && !p->dead) {
                                             INT64 got = 0, all = -1;
                                             o->get_BytesReceived(&got);
                                             o->get_TotalBytesToReceive(&all);
                                             p->ev.on_download_progress(uint64_t(got), all);
                                         }
                                         return S_OK;
                                     }).Get(),
                                     &t);
        op->add_StateChanged(Callback<ICoreWebView2StateChangedEventHandler>([weak, target](ICoreWebView2DownloadOperation* o, IUnknown*) -> HRESULT {
                                 auto p = weak.lock();
                                 if (!p || p->dead) return S_OK;
                                 COREWEBVIEW2_DOWNLOAD_STATE state{};
                                 o->get_State(&state);
                                 if (state == COREWEBVIEW2_DOWNLOAD_STATE_IN_PROGRESS) return S_OK;
                                 p->download.Reset();
                                 if (state == COREWEBVIEW2_DOWNLOAD_STATE_COMPLETED) p->ev.on_download_done(target);
                                 else {
                                     COREWEBVIEW2_DOWNLOAD_INTERRUPT_REASON why{};
                                     o->get_InterruptReason(&why);
                                     p->log("download interrupted, reason " + std::to_string(int(why)));
                                     p->ev.on_download_interrupted(target);
                                 }
                                 return S_OK;
                             }).Get(),
                             &t);
    }

    void wire() {
        std::weak_ptr<Page> weak = weak_from_this();
        EventRegistrationToken t{};
        ComPtr<ICoreWebView2Settings> settings;
        web->get_Settings(&settings);
        // if these cannot be switched off the page is not loaded
        if (!settings || FAILED(settings->put_AreHostObjectsAllowed(FALSE)) || FAILED(settings->put_IsWebMessageEnabled(FALSE))) return fail("settings");
        settings->put_AreDevToolsEnabled(FALSE);
        if (opt.off_screen) settings->put_AreDefaultScriptDialogsEnabled(FALSE);

        web->add_NavigationStarting(
            Callback<ICoreWebView2NavigationStartingEventHandler>([weak](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) -> HRESULT {
                auto p = weak.lock();
                if (!p || p->dead) {
                    a->put_Cancel(TRUE);
                    return S_OK;
                }
                LPWSTR s = nullptr;
                a->get_Uri(&s);
                const std::string url = take(s);
                BOOL gesture = FALSE;
                a->get_IsUserInitiated(&gesture);
                UINT64 id = 0;
                a->get_NavigationId(&id);
                switch (p->verdict(url, gesture != FALSE)) {
                    case NavVerdict::Load:
                        p->main_nav = id;
                        if (p->download_nav == id) p->download_nav = 0;   // redirected back to a Nexus page
                        break;
                    case NavVerdict::DownloadOnly: p->download_nav = id; break;
                    case NavVerdict::Nxm:
                        a->put_Cancel(TRUE);
                        p->ev.on_nxm(url);
                        break;
                    case NavVerdict::External:
                        a->put_Cancel(TRUE);
                        p->ev.on_open_external(url);
                        break;
                    case NavVerdict::Drop:
                        a->put_Cancel(TRUE);
                        p->log("not loaded " + redact_address(url));
                        break;
                }
                return S_OK;
            }).Get(),
            &t);
        // a file server's answer that is a page and not a file does not stay in the window
        web->add_ContentLoading(Callback<ICoreWebView2ContentLoadingEventHandler>([weak](ICoreWebView2* v, ICoreWebView2ContentLoadingEventArgs* a) -> HRESULT {
                                    auto p = weak.lock();
                                    UINT64 id = 0;
                                    a->get_NavigationId(&id);
                                    if (p && !p->dead && p->download_nav && id == p->download_nav) {
                                        v->Stop();
                                        p->navigate(p->current);
                                    }
                                    return S_OK;
                                }).Get(),
                                &t);
        web->add_NavigationCompleted(
            Callback<ICoreWebView2NavigationCompletedEventHandler>([weak](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* a) -> HRESULT {
                auto p = weak.lock();
                if (!p || p->dead) return S_OK;
                BOOL ok = FALSE;
                a->get_IsSuccess(&ok);
                UINT64 id = 0;
                a->get_NavigationId(&id);
                if (ok || id != p->main_nav) return S_OK;
                COREWEBVIEW2_WEB_ERROR_STATUS status{};
                a->get_WebErrorStatus(&status);
                int http = 0;
                ComPtr<ICoreWebView2NavigationCompletedEventArgs2> a2;
                if (SUCCEEDED(a->QueryInterface(IID_PPV_ARGS(&a2)))) a2->get_HttpStatusCode(&http);
                // the site answering (a check page answers 403) is its page; a download ends a navigation too
                if (http > 0 || status == COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED || status == COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_ABORTED)
                    return S_OK;
                p->log("page not loaded, web error " + std::to_string(int(status)));
                p->fail("the page did not load");
                return S_OK;
            }).Get(),
            &t);
        web->add_SourceChanged(Callback<ICoreWebView2SourceChangedEventHandler>([weak](ICoreWebView2* v, ICoreWebView2SourceChangedEventArgs*) -> HRESULT {
                                   auto p = weak.lock();
                                   if (!p || p->dead) return S_OK;
                                   LPWSTR s = nullptr;
                                   v->get_Source(&s);
                                   p->address = take(s);
                                   InvalidateRect(p->hwnd, nullptr, FALSE);
                                   p->ev.on_address(p->address);
                                   return S_OK;
                               }).Get(),
                               &t);
        web->add_NewWindowRequested(
            Callback<ICoreWebView2NewWindowRequestedEventHandler>([weak](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) -> HRESULT {
                a->put_Handled(TRUE);   // never a second browser window
                auto p = weak.lock();
                BOOL gesture = FALSE;
                a->get_IsUserInitiated(&gesture);
                if (!p || p->dead || !gesture) return S_OK;
                LPWSTR s = nullptr;
                a->get_Uri(&s);
                const std::string url = take(s);
                switch (p->verdict(url, true)) {
                    case NavVerdict::Load: p->navigate(url); break;
                    case NavVerdict::External: p->ev.on_open_external(url); break;
                    case NavVerdict::Nxm: p->ev.on_nxm(url); break;
                    default: break;
                }
                return S_OK;
            }).Get(),
            &t);
        web->add_HistoryChanged(Callback<ICoreWebView2HistoryChangedEventHandler>([weak](ICoreWebView2* w, IUnknown*) -> HRESULT {
                                    BOOL can = FALSE;
                                    w->get_CanGoBack(&can);
                                    if (auto p = weak.lock(); p && !p->dead && p->can_back != (can != FALSE)) {
                                        p->can_back = p->view.can_back = can != FALSE;
                                        InvalidateRect(p->buttons[0], nullptr, FALSE);
                                    }
                                    return S_OK;
                                }).Get(),
                                &t);
        web->add_PermissionRequested(Callback<ICoreWebView2PermissionRequestedEventHandler>([](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* a) -> HRESULT {
                                         a->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
                                         return S_OK;
                                     }).Get(),
                                     &t);
        web->add_ProcessFailed(Callback<ICoreWebView2ProcessFailedEventHandler>([weak](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* a) -> HRESULT {
                                   COREWEBVIEW2_PROCESS_FAILED_KIND kind{};
                                   a->get_ProcessFailedKind(&kind);
                                   if (auto p = weak.lock(); p && (kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED ||
                                                                   kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED))
                                       p->fail("the browser stopped");
                                   return S_OK;
                               }).Get(),
                               &t);
        // a link to another program (nxm:) never starts it from here
        ComPtr<ICoreWebView2_18> web18;
        if (SUCCEEDED(web.As(&web18)))
            web18->add_LaunchingExternalUriScheme(
                Callback<ICoreWebView2LaunchingExternalUriSchemeEventHandler>([weak](ICoreWebView2*, ICoreWebView2LaunchingExternalUriSchemeEventArgs* a) -> HRESULT {
                    a->put_Cancel(TRUE);
                    LPWSTR s = nullptr;
                    a->get_Uri(&s);
                    const std::string url = take(s);
                    if (auto p = weak.lock(); p && !p->dead && p->verdict(url, true) == NavVerdict::Nxm) p->ev.on_nxm(url);
                    return S_OK;
                }).Get(),
                &t);
        ComPtr<ICoreWebView2_4> web4;
        if (FAILED(web.As(&web4))) return fail("this runtime cannot report downloads");
        web4->add_DownloadStarting(Callback<ICoreWebView2DownloadStartingEventHandler>([weak](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* a) -> HRESULT {
                                       if (auto p = weak.lock()) p->on_download(a);
                                       else a->put_Cancel(TRUE);
                                       return S_OK;
                                   }).Get(),
                                   &t);
        controller->add_MoveFocusRequested(
            Callback<ICoreWebView2MoveFocusRequestedEventHandler>([weak](ICoreWebView2Controller*, ICoreWebView2MoveFocusRequestedEventArgs* a) -> HRESULT {
                auto p = weak.lock();
                if (!p || p->dead) return S_OK;
                COREWEBVIEW2_MOVE_FOCUS_REASON reason{};
                a->get_Reason(&reason);
                a->put_Handled(TRUE);
                SetFocus(p->buttons[reason == COREWEBVIEW2_MOVE_FOCUS_REASON_PREVIOUS ? 1 : 2]);
                return S_OK;
            }).Get(),
            &t);
    }

    bool start() {
        std::error_code ec;
        std::filesystem::create_directories(opt.profile_dir, ec);
        std::weak_ptr<Page> weak = weak_from_this();
        const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(
            opt.runtime_folder.empty() ? nullptr : opt.runtime_folder.c_str(), opt.profile_dir.c_str(), nullptr,
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([weak](HRESULT h, ICoreWebView2Environment* env) -> HRESULT {
                auto p = weak.lock();
                if (!p || p->dead) return S_OK;
                if (FAILED(h) || !env) {
                    p->fail("the browser did not start");
                    return S_OK;
                }
                const HRESULT made = env->CreateCoreWebView2Controller(
                    p->hwnd, Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([weak](HRESULT h2, ICoreWebView2Controller* c) -> HRESULT {
                                 auto q = weak.lock();
                                 if (!q || q->dead) {
                                     if (c) c->Close();
                                     return S_OK;
                                 }
                                 if (FAILED(h2) || !c || FAILED(c->get_CoreWebView2(&q->web)) || !q->web) {
                                     q->fail("the browser did not start");
                                     return S_OK;
                                 }
                                 q->controller = c;
                                 if (!webview_process_signed(q->web.Get())) {
                                     q->fail("the browser that started is not signed by Microsoft");
                                     return S_OK;
                                 }
                                 q->wire();
                                 if (q->dead) return S_OK;
                                 q->arrange();
                                 if (!q->pending.empty()) q->navigate(q->pending);
                                 q->pending.clear();
                                 return S_OK;
                             }).Get());
                if (FAILED(made)) p->fail("the browser did not start");
                return S_OK;
            }).Get());
        return SUCCEEDED(hr);
    }

    static LRESULT CALLBACK button_wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
        auto* p = reinterpret_cast<Page*>(GetWindowLongPtrW(GetParent(h), GWLP_USERDATA));
        if (!p) return DefWindowProcW(h, m, w, l);
        if (m == WM_GETDLGCODE) return DLGC_WANTALLKEYS;
        if (p->view.asking() && m == WM_KEYDOWN) {
            if (w == VK_TAB || w == VK_LEFT || w == VK_RIGHT) return p->choose(1 - p->ask_at), 0;
            if (w == VK_ESCAPE) return p->command(kKeep), 0;
        }
        if (m == WM_KEYDOWN && w == VK_TAB) {
            for (int i = 0; i < 4; ++i)
                if (p->buttons[i] == h) p->focus_step(i, GetKeyState(VK_SHIFT) < 0);
            return 0;
        }
        if (m == WM_KEYDOWN && w == VK_RETURN) {
            p->command(GetDlgCtrlID(h));
            return 0;
        }
        if (m == WM_KEYDOWN && w == VK_ESCAPE) {
            p->command(kClose);
            return 0;
        }
        return CallWindowProcW(p->button_proc, h, m, w, l);
    }

    static LRESULT CALLBACK wndproc(HWND h, UINT m, WPARAM w, LPARAM l) {
        auto* p = reinterpret_cast<Page*>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (!p) return DefWindowProcW(h, m, w, l);
        const std::shared_ptr<Page> keep = p->shared_from_this();
        switch (m) {
            case WM_ERASEBKGND: return 1;
            case WM_PAINT: {
                PAINTSTRUCT ps{};
                HDC dc = BeginPaint(h, &ps);
                RECT r{};
                GetClientRect(h, &r);
                HDC mem = CreateCompatibleDC(dc);
                HBITMAP bmp = CreateCompatibleBitmap(dc, r.right, r.bottom);
                HGDIOBJ old = SelectObject(mem, bmp);
                const Chrome::Layout lay = p->chrome.layout(mem, p->view, r.right, r.bottom);
                SetDCBrushColor(mem, RGB(13, 13, 18));
                FillRect(mem, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
                p->chrome.paint(mem, lay, p->view, p->address);
                BitBlt(dc, 0, 0, r.right, r.bottom, mem, 0, 0, SRCCOPY);
                SelectObject(mem, old);
                DeleteObject(bmp);
                DeleteDC(mem);
                EndPaint(h, &ps);
                return 0;
            }
            case WM_DRAWITEM: {
                const auto* d = reinterpret_cast<const DRAWITEMSTRUCT*>(l);
                const int i = int(d->CtlID) - kBack;
                if (i >= 0 && i < Chrome::kCount)
                    p->chrome.button(d->hDC, d->rcItem, p->view, i, i >= 4 ? i - 4 == p->ask_at : (d->itemState & ODS_FOCUS) != 0, (d->itemState & ODS_SELECTED) != 0);
                return TRUE;
            }
            case WM_COMMAND:
                if (HIWORD(w) == BN_CLICKED) p->command(LOWORD(w));
                return 0;
            case WM_SIZE:
                p->arrange();
                if (w != SIZE_MINIMIZED) p->place_card();
                return 0;
            case WM_MOVE:
                if (!IsIconic(h)) p->place_card();
                if (p->controller) p->controller->NotifyParentWindowPositionChanged();
                return 0;
            case WM_DPICHANGED: {
                p->chrome.set_scale(float(HIWORD(w)) / 96.f);
                const auto* r = reinterpret_cast<const RECT*>(l);
                SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
                p->arrange();
                return 0;
            }
            case WM_GETMINMAXINFO: {
                auto* mm = reinterpret_cast<MINMAXINFO*>(l);
                MONITORINFO mi{sizeof mi, {}, {}, 0};
                mm->ptMinTrackSize = {p->chrome.px(880), p->chrome.px(560)};
                if (!p->opt.off_screen && GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi))   // never larger than the screen
                    mm->ptMinTrackSize = {std::min(mm->ptMinTrackSize.x, (mi.rcWork.right - mi.rcWork.left) * 8 / 10), std::min(mm->ptMinTrackSize.y, (mi.rcWork.bottom - mi.rcWork.top) * 8 / 10)};
                return 0;
            }
            case WM_TIMER:
                if (w == kPointer) p->pointer_tick();
                else if (w == kCard) p->card_tick();
                return 0;
            case WM_ACTIVATE:
                if (LOWORD(w) == WA_INACTIVE) p->release_mouse();
                else if (p->view.asking() && !p->dead) return p->choose(p->ask_at), 0;   // the keyboard goes back to the question
                return DefWindowProcW(h, m, w, l);
            case WM_SYSCOMMAND:   // the program goes down with it: a window above it cannot be minimised alone
                if ((w & 0xFFF0) == SC_MINIMIZE && p->opt.owner) {
                    ShowWindow(static_cast<HWND>(p->opt.owner), SW_MINIMIZE);
                    return 0;
                }
                return DefWindowProcW(h, m, w, l);
            case WM_NCDESTROY:   // the program's window went first and took this one (and its card) with it
                p->card = nullptr;
                p->hwnd = nullptr;
                p->destroy();
                return DefWindowProcW(h, m, w, l);
            case WM_CLOSE:
                if (!p->dead) p->ev.on_close();
                return 0;
            case kDie:
                p->destroy();
                return 0;
            default: return DefWindowProcW(h, m, w, l);
        }
    }

    bool refuse(const std::string& why) {
        if (opt.log) opt.log("not started: " + why);
        return false;
    }

    bool create(const NexusView& v) {
        const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (com == RPC_E_CHANGED_MODE || !webview_runtime_available(opt.runtime_folder)) return false;
        // a sign-in that "Sign out" could not remove yet goes first
        std::error_code marked;
        if (std::filesystem::exists(profile_marker(opt.profile_dir), marked) && !forget_browser_profile(opt.profile_dir, 4)) return refuse("the old sign-in could not be removed");
        if (const std::string why = webview_refusal(system_webview_probe(opt.profile_dir, opt.runtime_folder)); !why.empty()) return refuse(why);
        static const ATOM atom = [] {
            WNDCLASSEXW c{};
            c.cbSize = sizeof c;
            c.lpfnWndProc = &Page::wndproc;
            c.hInstance = GetModuleHandleW(nullptr);
            c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            c.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
            c.lpszClassName = kClass;
            return RegisterClassExW(&c);
        }();
        if (!atom) return false;
        pad = v.pad;
        pad_options = v.pad_options;
        POINT at{};
        GetCursorPos(&at);
        const HWND owner = static_cast<HWND>(opt.owner);
        MONITORINFO mi{};
        mi.cbSize = sizeof mi;
        GetMonitorInfoW(owner ? MonitorFromWindow(owner, MONITOR_DEFAULTTOPRIMARY) : MonitorFromPoint(at, MONITOR_DEFAULTTOPRIMARY), &mi);
        const int x = opt.off_screen ? -32000 : mi.rcWork.left, y = opt.off_screen ? -32000 : mi.rcWork.top;
        hwnd = CreateWindowExW(opt.off_screen ? WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW : 0, kClass, widen(v.title).c_str(), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y, 800,
                               600, owner, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!hwnd) return false;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
        const BOOL dark = TRUE;
        DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof dark);
        const HDC dc = GetDC(hwnd);
        using DpiFn = UINT(WINAPI*)(HWND);
        const auto dpi_for = reinterpret_cast<DpiFn>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow")));
        chrome.set_scale(float(dpi_for ? dpi_for(hwnd) : UINT(GetDeviceCaps(dc, LOGPIXELSX))) / 96.f);
        ReleaseDC(hwnd, dc);
        for (int i = 0; i < Chrome::kCount; ++i) {
            buttons[i] = CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0, hwnd,
                                         reinterpret_cast<HMENU>(static_cast<INT_PTR>(kBack + i)), GetModuleHandleW(nullptr), nullptr);
            if (!buttons[i]) return false;
            button_proc = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(buttons[i], GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Page::button_wndproc)));
        }
        const int wa = mi.rcWork.right - mi.rcWork.left, ha = mi.rcWork.bottom - mi.rcWork.top;
        const int w = opt.off_screen ? chrome.px(1180) : std::min(chrome.px(1180), wa), ht = opt.off_screen ? chrome.px(820) : std::min(chrome.px(820), ha);
        SetWindowPos(hwnd, nullptr, opt.off_screen ? -32000 : mi.rcWork.left + (wa - w) / 2, opt.off_screen ? -32000 : mi.rcWork.top + (ha - ht) / 2, w, ht,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        apply(v);
        ShowWindow(hwnd, opt.off_screen ? SW_SHOWNOACTIVATE : SW_SHOW);
        if (!opt.off_screen) SetForegroundWindow(hwnd);
        show_card();
        return start();
    }
};

class WebViewWindow final : public INexusWindow {
public:
    WebViewWindow(INexusWindowEvents& events, NexusWindowOptions options) : ev_(events), opt_(std::move(options)) {}
    ~WebViewWindow() override {
        if (page_) page_->destroy();
    }

    bool open(const NexusView& view) override {
        if (is_open()) return true;
        if (page_) page_->destroy();
        page_ = std::make_shared<Page>(ev_, opt_);
        if (page_->create(view)) return true;
        page_->destroy();
        page_.reset();
        return false;
    }
    void navigate(const std::string& url) override {
        if (is_open()) page_->navigate(url);
    }
    void set_view(const NexusView& view) override {
        if (is_open()) page_->apply(view);
    }
    void close() override {
        if (!is_open()) return;
        // torn down from the message loop: this may be running inside one of the page's own events
        page_->release_mouse();
        page_->dead = true;
        page_->drop_card();
        page_->give_back();
        if (page_->download) page_->download->Cancel();
        ShowWindow(page_->hwnd, SW_HIDE);
        PostMessageW(page_->hwnd, kDie, 0, 0);
    }
    bool is_open() const override { return page_ && !page_->dead && page_->hwnd; }
    void pad_button(PadButton b, bool down, PadFamily f) override {
        if (is_open()) page_->pad_button(b, down, f);
    }
    void pad_axis(PadAxis a, float v, PadFamily f) override {
        if (is_open()) page_->pad_axis(a, v, f);
    }
    void activate() override {
        if (is_open() && !opt_.off_screen) SetForegroundWindow(page_->hwnd);
    }

private:
    INexusWindowEvents& ev_;
    NexusWindowOptions opt_;
    std::shared_ptr<Page> page_;
};

}  // namespace

std::unique_ptr<INexusWindow> make_webview_window(INexusWindowEvents& events, NexusWindowOptions options) {
    return std::make_unique<WebViewWindow>(events, std::move(options));
}

}  // namespace desmm::ui

#endif
