// SPDX-License-Identifier: MIT
// The safety rules around the Nexus sign-in: a request with the key is never redirected; the key, the account's name
// and address queries stay out of logs, reports and collection codes; "Sign out" removes the window's profile; the
// window does not start when its browser was swapped. Nothing here contacts Nexus or shows a window, and nothing
// writes to the registry.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#endif

#include <miniz.h>

#include <atomic>
#include <thread>

#include "desmm/browser_profile.hpp"
#include "desmm/collection.hpp"
#include "desmm/nexus.hpp"
#include "fake_nexus.hpp"
#include "ui/nexus_window_guard.hpp"
#include "ui/nexus_window_win32.hpp"
#ifdef DESMM_TEST_HAS_UI
#include "ui/backend_core.hpp"
#endif

using namespace desmm::ui;

namespace {

const char* const kKey = "TESTKEY-0123456789-abcdefghijklmnop";

#ifdef _WIN32
// Answers every request with `answer` on 127.0.0.1 and counts them.
struct Server {
    SOCKET listener = INVALID_SOCKET;
    int port = 0;
    std::atomic<int> hits{0};
    std::string answer;
    std::thread thread;
    Server() {
        WSADATA w{};
        WSAStartup(MAKEWORD(2, 2), &w);
        listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(listener, reinterpret_cast<sockaddr*>(&a), sizeof a);
        listen(listener, 8);
        int n = sizeof a;
        getsockname(listener, reinterpret_cast<sockaddr*>(&a), &n);
        port = ntohs(a.sin_port);
        answer = "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 2\r\n\r\nok";
        thread = std::thread([this] {
            for (;;) {
                const SOCKET c = accept(listener, nullptr, nullptr);
                if (c == INVALID_SOCKET) return;
                const DWORD wait = 3000;
                setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&wait), sizeof wait);
                char buf[4096];
                if (recv(c, buf, sizeof buf, 0) > 0) {
                    ++hits;
                    send(c, answer.data(), int(answer.size()), 0);
                }
                shutdown(c, SD_SEND);
                closesocket(c);
            }
        });
    }
    ~Server() {
        closesocket(listener);
        thread.join();
        WSACleanup();
    }
    std::string url() const { return "http://127.0.0.1:" + std::to_string(port) + "/x"; }
};
#endif

// Passes everything to the fake Nexus and notes how requests with the key were marked.
struct Watching final : IHttpClient {
    IHttpClient& next;
    int keyed = 0, keyed_followable = 0, redirect = 0;
    explicit Watching(IHttpClient& n) : next(n) {}
    Status get(const HttpRequest& rq, const HttpCallbacks& cb) override {
        bool key = false;
        for (const auto& h : rq.headers) key = key || h.first == "apikey";
        if (key) {
            ++keyed;
            if (!rq.no_redirect) ++keyed_followable;
        }
        if (redirect) {
            HttpHead h;
            h.status = redirect;
            h.headers.emplace_back("location", "https://elsewhere.example/");
            if (cb.on_head) cb.on_head(h);
            return ok_status();
        }
        return next.get(rq, cb);
    }
};

std::string everything_under(const fs::path& root) {
    std::string all;
    std::error_code ec;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file(ec)) all += path_to_utf8(it->path()) + "\n" + th::read_file(it->path()) + "\n";
    return all;
}

std::string unzipped(const fs::path& zip) {
    const std::string bytes = th::read_file(zip);
    mz_zip_archive a{};
    CHECK(mz_zip_reader_init_mem(&a, bytes.data(), bytes.size(), 0));
    std::string all;
    for (mz_uint i = 0; i < mz_zip_reader_get_num_files(&a); ++i) {
        size_t n = 0;
        void* data = mz_zip_reader_extract_to_heap(&a, i, &n, 0);
        CHECK(data);
        if (data) all.append(static_cast<const char*>(data), n);
        mz_free(data);
    }
    mz_zip_reader_end(&a);
    return all;
}

bool has_text(const std::string& all, const std::string& what) { return all.find(what) != std::string::npos; }

}  // namespace

#ifdef _WIN32
TEST(safety_a_request_with_the_key_is_not_redirected) {
    Server other, first;
    first.answer = "HTTP/1.1 302 Found\r\nConnection: close\r\nLocation: " + other.url() + "\r\nContent-Length: 0\r\n\r\n";
    auto http = make_default_http_client();
    auto status_of = [&](bool keyed, bool marked) {
        HttpRequest rq;
        rq.url = first.url();
        rq.timeout_ms = 5000;
        rq.no_redirect = marked;
        if (keyed) rq.headers.emplace_back("ApiKey", "not-a-real-key");
        int status = 0;
        HttpCallbacks cb;
        cb.on_head = [&](const HttpHead& h) {
            status = h.status;
            return true;
        };
        cb.on_data = [](const void*, size_t) { return true; };
        CHECK_OK(http->get(rq, cb));
        return status;
    };
    CHECK_EQ(status_of(true, false), 302);   // the header alone is enough
    CHECK_EQ(status_of(false, true), 302);
    CHECK_EQ(other.hits.load(), 0);
    CHECK_EQ(status_of(false, false), 200);   // without a key a redirect is followed as before
    CHECK_EQ(other.hits.load(), 1);
}
#endif

TEST(safety_every_nexus_request_with_the_key_is_marked) {
    Rig r;
    r.chain();
    r.net.premium = true;
    Watching net(r.net);
    ManagerOptions o = r.env.options();
    o.http = &net;
    o.nexus_keys = &r.keys;
    o.nexus_sleep = [](int) {};
    auto m = Manager::open(std::move(o));
    CHECK_OK(m);
    CHECK_OK(m.value()->nexus_sign_in(kKey));
    CHECK_OK(m.value()->nexus_search({}));
    NexusInstallRequest rq;
    rq.mod_id = 103;
    rq.mod_name = "Mod 103";
    NexusFilePick p;
    p.file_id = 1030;
    rq.files.push_back(p);
    CHECK_OK(m.value()->install_nexus(rq));
    CHECK(net.keyed >= 3);
    CHECK_EQ(net.keyed_followable, 0);
    // a redirect answered to such a request is an error, not something to go after
    net.redirect = 302;
    auto again = m.value()->nexus_refresh_user();
    CHECK(!again.ok());
}

TEST(safety_addresses_in_errors_carry_no_query) {
    CHECK_EQ(url_for_messages("https://x.example/a/b?key=SECRET&expires=1#t"), std::string("https://x.example/a/b"));
    const Status st = validate_url("ftp://x.example/a?key=SECRET", {});
    CHECK(!st.ok());
    CHECK(!has_text(st.error().message + st.error().subject, "SECRET"));
}

#ifdef DESMM_TEST_HAS_UI
TEST(safety_key_and_account_stay_out_of_logs_reports_and_codes) {
    Rig r;
    r.mod(101);
    r.mod(103);
    r.net.premium = true;
    CoreBackendOptions bo;
    bo.locate.mods_dir = path_to_utf8(r.env.mods());
    bo.locate.data_dir = path_to_utf8(r.env.root / "data");
    bo.locate.use_environment = bo.locate.probe_running_process = bo.locate.search_near_executable = false;
    bo.http = &r.net;
    bo.nexus_keys = &r.keys;
    bo.downloads = r.downloads();
    bo.nxm_root = "Software\\DesmmTestNoSuchKey";
    CoreBackend be(bo);
    NexusAccount who;
    CHECK(be.nexus_sign_in(kKey, who).ok);
    CHECK_EQ(who.name, r.net.account);
    NexusInstallUi one;
    one.mod_id = 101;
    one.mod_name = "Mod 101";
    one.main_file = 1010;
    CHECK(be.install_nexus(one, {}, nullptr).ok);
    r.net.broken.insert(103);   // a failed download, whose address is a signed link
    one.mod_id = 103;
    one.mod_name = "Mod 103";
    one.main_file = 1030;
    CHECK(!be.install_nexus(one, {}, nullptr).ok);
    CHECK(!be.install_nexus_link("nxm://demonssouls/mods/103/files/1030?key=NXMSECRET&expires=4000000000&user_id=7", {}, nullptr).ok);
    // even something that slipped into a message is taken out
    be.log_line("oops " + std::string(kKey) + " for " + r.net.account + " at https://cdn.example/f.zip?md5=SIGNEDSECRET&expires=1 end");
    ShareResult share;
    CHECK(be.collection_export("Mine", "", share).ok);
    const fs::path report = r.env.root / "report.zip";
    CHECK(be.make_report(path_to_utf8(report)).ok);

    const std::string log = everything_under(r.env.root / "data") + everything_under(r.env.mods());
    const std::string rep = unzipped(report);
    auto back = collection_from_code(share.code);
    CHECK_OK(back);
    const std::string shared = share.code + share.file_text + collection_to_file_text(back.value());
    CHECK(has_text(log, "oops *** for *** at https://cdn.example/f.zip end"));
    CHECK(has_text(rep, "oops *** for *** at"));
    for (const std::string& secret : {std::string(kKey), r.net.account, std::string("secret.mail@"), std::string("NXMSECRET"), std::string("SIGNEDSECRET")}) {
        CHECK(!has_text(log, secret));      // every file of the manager: logs, cache, state
        CHECK(!has_text(rep, secret));
        CHECK(!has_text(shared, secret));
    }
}
#endif

TEST(safety_no_source_reads_cookies) {
    std::error_code ec;
    std::string found;
    for (const char* dir : {"src", "include"})
        for (fs::recursive_directory_iterator it(path_from_utf8(DESMM_SOURCE_DIR) / dir, ec), end; !ec && it != end; it.increment(ec))
            if (it->is_regular_file(ec)) {
                const std::string text = th::read_file(it->path());
                for (const char* call : {"get_CookieManager", "ICoreWebView2CookieManager", "ExecuteScript", "AddScriptToExecuteOnDocumentCreated", "CallDevToolsProtocolMethod"})
                    if (has_text(text, call)) found += path_to_utf8(it->path().filename()) + ":" + call + " ";
            }
    CHECK_EQ(found, std::string());
}

#ifdef _WIN32
TEST(safety_sign_out_removes_the_window_profile) {
    Rig r;
    const fs::path profile = r.m->where().manager_dir / "nexus-browser";
    th::write_file(profile / "EBWebView" / "Default" / "Cookies", "session");
    CHECK_OK(r.m->nexus_sign_out());
    CHECK(!fs::exists(profile));
    CHECK(r.keys.load()->empty());

    // still held by the closing browser: marked, and gone the next time
    th::write_file(profile / "EBWebView" / "Cookies", "session");
    const HANDLE held = CreateFileW((profile / "EBWebView" / "Cookies").c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(held != INVALID_HANDLE_VALUE);
    CHECK(!forget_browser_profile(profile, 2));
    CHECK(fs::exists(profile_marker(profile)));
    CloseHandle(held);
    CHECK(forget_browser_profile(profile, 2));
    CHECK(!fs::exists(profile) && !fs::exists(profile_marker(profile)));
}

TEST(safety_window_refuses_a_swapped_or_altered_browser) {
    th::TempDir tmp;
    WebViewProbe clean;
    clean.profile_dir = tmp.path() / "nexus-browser";
    clean.env_names = {L"PATH", L"COREWEBVIEW2_MAX_INSTANCES"};
    clean.app_ids = {L"desmm-ui.exe", L"*"};
    clean.registry_has = [](bool, const std::wstring&, const std::wstring&) { return false; };
    clean.microsoft_signed = [](const fs::path&) { return true; };
    CHECK_EQ(webview_refusal(clean), std::string());

    for (const wchar_t* name : {L"WEBVIEW2_BROWSER_EXECUTABLE_FOLDER", L"WEBVIEW2_USER_DATA_FOLDER", L"webview2_additional_browser_arguments", L"WEBVIEW2_RELEASE_CHANNELS",
                                L"WEBVIEW2_CHANNEL_SEARCH_KIND", L"WEBVIEW2_PIPE_FOR_SCRIPT_DEBUGGER", L"WEBVIEW2_WAIT_FOR_SCRIPT_DEBUGGER"}) {
        WebViewProbe p = clean;
        p.env_names.push_back(name);
        CHECK(!webview_refusal(p).empty());
    }
    for (const wchar_t* key : {L"BrowserExecutableFolder", L"AdditionalBrowserArguments", L"ReleaseChannels", L"ChannelSearchKind", L"UserDataFolder", L"LoaderOverride"})
        for (const bool hive : {true, false})
            for (const std::wstring& id : clean.app_ids) {
                WebViewProbe p = clean;
                p.registry_has = [&](bool machine, const std::wstring& k, const std::wstring& value) {
                    return machine == hive && k.find(key) != std::wstring::npos && (value == id || (value.empty() && k.find(id) != std::wstring::npos));
                };
                CHECK(!webview_refusal(p).empty());
            }

    WebViewProbe p = clean;
    p.runtime_dirs = {tmp.path() / "runtime"};
    th::write_file(tmp.path() / "runtime" / "msedgewebview2.exe", "not signed");
    p.microsoft_signed = signed_by_microsoft;
    CHECK(!webview_refusal(p).empty());

    // the profile, or the browser's folder inside it, is a junction to somewhere else
    fs::create_directories(tmp.path() / "elsewhere");
    th::write_file(tmp.path() / "elsewhere" / "keep.txt", "keep");
    const std::wstring cmd = L"mklink /J \"" + clean.profile_dir.wstring() + L"\" \"" + (tmp.path() / "elsewhere").wstring() + L"\" >nul";
    CHECK_EQ(_wsystem(cmd.c_str()), 0);
    CHECK(is_link(clean.profile_dir));
    CHECK(!webview_refusal(clean).empty());
    CHECK(forget_browser_profile(clean.profile_dir, 2));                  // removes the junction
    CHECK(fs::exists(tmp.path() / "elsewhere" / "keep.txt"));              // never what it pointed at
    CHECK(!fs::exists(clean.profile_dir));
}

TEST(safety_this_pc_runtime_is_signed_and_a_variable_stops_the_window) {
    CHECK(!signed_by_microsoft(path_from_utf8("no-such-file.exe")));
    wchar_t self[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    CHECK(!signed_by_microsoft(self));   // our own build carries no signature
    th::TempDir tmp;
    const WebViewProbe real = system_webview_probe(tmp.path() / "p", L"");
    for (const fs::path& dir : real.runtime_dirs)
        if (fs::exists(dir / kWebViewExe)) CHECK(signed_by_microsoft(dir / kWebViewExe));
#ifdef DESMM_HAVE_WEBVIEW2
    if (!webview_runtime_available()) {
        std::printf("    (no WebView2 runtime on this PC: the window part did not run)\n");
        return;
    }
    struct Silent final : INexusWindowEvents {
        void on_address(const std::string&) override {}
        bool on_download_start(const std::string&, const std::string&, int64_t, fs::path*) override { return false; }
        void on_download_progress(uint64_t, int64_t) override {}
        void on_download_done(const fs::path&) override {}
        void on_download_interrupted(const fs::path&) override {}
        void on_nxm(const std::string&) override {}
        void on_open_external(const std::string&) override {}
        void on_open_in_browser() override {}
        void on_later() override {}
        void on_failed(const std::string&) override {}
    } events;
    std::string said;
    NexusWindowOptions o;
    o.profile_dir = tmp.path() / "profile";
    o.off_screen = true;
    o.log = [&](const std::string& line) { said += line; };
    SetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS", L"--proxy-server=127.0.0.1:1");
    auto window = make_webview_window(events, o);
    const bool opened = window->open(NexusView{});
    SetEnvironmentVariableW(L"WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS", nullptr);
    CHECK(!opened && !window->is_open());
    CHECK(has_text(said, "WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS"));
    CHECK(!has_text(said, "proxy-server"));   // the name, never the value
    CHECK(!fs::exists(o.profile_dir));
#endif
}
#endif
