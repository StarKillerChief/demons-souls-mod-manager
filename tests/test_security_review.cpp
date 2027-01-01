// SPDX-License-Identifier: MIT
// Regression tests of the 2026-12 security review. Synthetic data only; no network, no window.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <new>

#include "desmm/art.hpp"
#include "desmm/incompatible.hpp"
#include "desmm/media.hpp"
#include "desmm/util.hpp"
#include "desmm/download.hpp"
#include "desmm/nexus.hpp"
#include "desmm/pair.hpp"
#include "helpers.hpp"
#include "ui/cmdline.hpp"
#include "ui/image_decode.hpp"
#include "ui/redact.hpp"
#ifdef DESMM_TEST_HAS_UI
#include "ui/app.hpp"
#include "ui/backend_fixture.hpp"
#endif

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#  include <shellapi.h>
#  include <psapi.h>
#endif

using namespace desmm;
using namespace desmm::ui;

// The largest single allocation asked of operator new while `g_watch` is on (nothing else changes).
static std::atomic<bool> g_watch{false};
static std::atomic<size_t> g_largest{0};
void* operator new(size_t n) {
    if (g_watch && n > g_largest) g_largest = n;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }

namespace {

#ifdef _WIN32
// What the program receives when Windows runs the registered command with `link` put where %1 stands, unescaped.
std::vector<std::string> argv_of(const std::wstring& registered, const std::wstring& link) {
    std::wstring line = registered;
    line.replace(line.find(L"%1"), 2, link);
    int n = 0;
    LPWSTR* w = CommandLineToArgvW(line.c_str(), &n);
    std::vector<std::string> out;
    for (int i = 1; i < n; ++i) out.push_back(path_to_utf8(fs::path(w[i])));
    LocalFree(w);
    return out;
}
const wchar_t* const kOldForm = L"\"C:\\p\\desmm-ui.exe\" \"%1\"";
const wchar_t* const kNewForm = L"\"C:\\p\\desmm-ui.exe\" --nxm-link \"%1\"";
#endif

const char* const kLink = "nxm://demonssouls/mods/91/files/1001?key=AbC&expires=9999999999";

bool only_link(const Args& a) { return a.opt.size() == (a.has("--nxm") ? 1u : 0u); }

}  // namespace

// ------------------------------------------------------------------------------------------------- H1: the command line

#ifdef _WIN32
TEST(secreview_h1_a_link_never_carries_options) {
    for (const wchar_t* form : {kOldForm, kNewForm}) {
        for (const wchar_t* link : {L"nxm://demonssouls/mods/1/files/1\" --snapshot \"C:\\x\\out.png",
                                    L"nxm://demonssouls/mods/1/files/1\" --apply-update \"\\\\host\\share\" --wait-pid 0 \"",
                                    L"NXM://demonssouls/mods/1/files/1\" --mods \"C:\\x", L"Nxm:\" --snapshot \"x",
                                    L"  nxm://demonssouls/mods/1/files/1\" --data \"C:\\x", L"nxm:x\" --update-test-server http://127.0.0.1:1 \"",
                                    L"nxm://demonssouls/mods/1/files/1\" \"--assets\" \"C:\\x"}) {
            const Args a = parse_args(argv_of(form, link));
            CHECK(only_link(a));
            for (const char* o : {"--snapshot", "--apply-update", "--mods", "--data", "--assets", "--update-test-server", "--wait-pid"}) CHECK(!a.has(o));
        }
    }
    // the honest link still arrives, through the old registration and the new one
    for (const wchar_t* form : {kOldForm, kNewForm}) {
        const Args a = parse_args(argv_of(form, L"nxm://demonssouls/mods/91/files/1001?key=AbC&expires=9999999999"));
        CHECK_EQ(a.get("--nxm"), std::string(kLink));
        CHECK(only_link(a));
    }
}
#endif

TEST(secreview_h1_the_marker_makes_everything_after_it_a_link) {
    const Args a = parse_args({"--nxm-link", "--snapshot", "x.png"});
    CHECK(a.opt.empty());
    const Args b = parse_args({"--nxm-link", std::string("  ") + kLink, "--snapshot", "x.png"});
    CHECK_EQ(b.get("--nxm"), std::string(kLink));
    CHECK(only_link(b));
}

TEST(secreview_h1_a_link_with_a_quote_or_a_control_character_is_refused) {
    for (const std::string& bad : {std::string("nxm://demonssouls/mods/1/files/2?key=a\"b&expires=1"), std::string("nxm://demonssouls/mods/1/files/2\""),
                                   std::string("nxm://demonssouls/mods/1/files/2\n--x"), std::string("nxm://demonssouls/mods/1/files/2\x01")}) {
        CHECK(!parse_args({bad}).has("--nxm"));
        CHECK(!parse_args({bad, "--snapshot", "x"}).has("--snapshot"));
    }
    CHECK(!parse_nxm_link("nxm://demonssouls/mods/1/files/2\"").ok());
    CHECK(!parse_nxm_link("nxm://demonssouls/mods/1/files/2?x=\"").ok());
}

TEST(secreview_h1_a_restart_keeps_the_options_and_never_the_link) {
    CHECK_EQ(relaunch_args({"--mods", "C:\\m", "--after-update"}), std::vector<std::string>({"--mods", "C:\\m"}));
    CHECK(relaunch_args({kLink}).empty());
    CHECK(relaunch_args({"--nxm-link", kLink, "extra"}).empty());
    CHECK(relaunch_args({std::string(" NXM:x"), "--mods", "C:\\m"}).empty());
}

TEST(secreview_h1_the_updater_only_works_on_the_folder_it_was_prepared_in) {
    const fs::path self = "C:\\Apps\\Manager\\.update\\updater.exe";
    CHECK(updater_program_dir(self, "C:\\Apps\\Manager").has_value());
    CHECK(updater_program_dir(self, "c:\\apps\\manager\\").has_value());
    CHECK_EQ(updater_program_dir(self, "C:\\Apps\\Manager").value_or(fs::path()), fs::path("C:\\Apps\\Manager"));
    for (const char* other : {"C:\\Apps", "C:\\Apps\\Other", "\\\\host\\share", "//host/share", "C:\\Apps\\Manager\\.update", "", "1", "..\\Manager"})
        CHECK(!updater_program_dir(self, other).has_value());
    // not the prepared updater, or one on a network path
    CHECK(!updater_program_dir("C:\\Apps\\Manager\\desmm-ui.exe", "C:\\Apps\\Manager").has_value());
    CHECK(!updater_program_dir("C:\\Apps\\Manager\\updater.exe", "C:\\Apps").has_value());
    CHECK(!updater_program_dir("\\\\host\\share\\.update\\updater.exe", "\\\\host\\share").has_value());
}

// ------------------------------------------------------------------------------------------------- M1: pictures

TEST(secreview_m1_oversized_pictures_are_refused_before_decoding) {
    const fs::path dir = fs::path(DESMM_SOURCE_DIR) / "tests" / "fixtures" / "security";
#ifdef _WIN32
    // libwebp allocates with malloc: the process's peak commit shows whether it decoded (first, before anything else raises it)
    auto peak = [] {
        PROCESS_MEMORY_COUNTERS c{};
        GetProcessMemoryInfo(GetCurrentProcess(), &c, sizeof c);
        return c.PeakPagefileUsage;
    };
    {
        const size_t before = peak();
        DecodedImage img;
        CHECK(!decode_image_file(dir / "huge.webp", img));
        CHECK(peak() < before + (256u << 20));
    }
#endif
    for (const char* name : {"over-pixels.webp", "huge.webp"}) {   // 4097 x 4097 and 16383 x 16383
        DecodedImage img;
        CHECK(!decode_image_file(dir / name, img));
        CHECK(img.rgba.empty());
    }
}

// ------------------------------------------------------------------------------------------------- M2: downloads

namespace {

// A server that never stops: chunks of 1000 bytes, no length unless asked for, up to 1 MB.
class Endless final : public IHttpClient {
public:
    uint64_t given = 0;
    std::optional<uint64_t> announced;
    std::vector<HttpRequest> requests;
    Status get(const HttpRequest& rq, const HttpCallbacks& cb) override {
        requests.push_back(rq);
        HttpHead h;
        h.status = 200;
        h.total_length = announced;
        h.content_length = announced;
        if (cb.on_head && !cb.on_head(h)) return ok_status();
        const std::string chunk(1000, 'x');
        for (int i = 0; i < 1000; ++i) {
            given += chunk.size();
            if (!cb.on_data(chunk.data(), chunk.size())) break;
        }
        return ok_status();
    }
};

DownloadRequest unverified(uint64_t size) {
    DownloadRequest r;
    r.url = "https://example.invalid/big.zip";
    r.size = size;
    r.allow_unverified = true;
    r.label = "Big";
    return r;
}

DownloadOptions capped(const th::TempDir& t) {
    DownloadOptions o;
    o.cache_dir = t / "cache";
    o.retry_delay_ms = 0;
    o.max_size = 10000;
    return o;
}

fs::path part_of(const th::TempDir& t) {
    std::error_code ec;
    for (auto& e : fs::directory_iterator(t / "cache/partial", ec)) return e.path();
    return {};
}

}  // namespace

TEST(secreview_m2_a_download_is_cut_while_it_streams) {
    for (const uint64_t size : {uint64_t(1000), uint64_t(0)}) {
        th::TempDir t;
        Endless http;
        auto r = download_to_cache(http, unverified(size), capped(t));
        CHECK_ERR(r, ErrorCode::SizeMismatch);
        CHECK(http.given <= 11000);
        CHECK(part_of(t).empty());
        CHECK_EQ(http.requests.size(), size_t(1));   // not tried again
    }
}

TEST(secreview_m2_an_announced_length_over_the_ceiling_is_refused_at_once) {
    th::TempDir t;
    Endless http;
    http.announced = 50000;
    CHECK_ERR(download_to_cache(http, unverified(0), capped(t)), ErrorCode::SizeMismatch);
    CHECK_EQ(http.given, uint64_t(0));
}

TEST(secreview_m2_resume_drops_a_partial_file_that_is_over_the_cap) {
    th::TempDir t;
    Endless http;
    const DownloadRequest rq = unverified(0);
    DownloadOptions o = capped(t);
    o.max_size = 2u << 20;
    th::write_file(t / "cache/partial" / "seed", "");
    {   // leave a partial file the honest way: cancel half way through
        OpContext ctx;
        std::atomic<bool> stop{false};
        ctx.cancel = &stop;
        ctx.on_progress = [&](const desmm::Progress&) { stop = true; };
        CHECK_ERR(download_to_cache(http, rq, o, ctx), ErrorCode::Cancelled);
    }
    fs::remove(t / "cache/partial/seed");
    const fs::path part = part_of(t);
    CHECK(!part.empty());
    th::write_file(part, std::string(20000, 'y'));
    o.max_size = 10000;
    http.requests.clear();
    CHECK_ERR(download_to_cache(http, rq, o), ErrorCode::SizeMismatch);
    CHECK(http.requests.size() == 1 && !http.requests[0].range_from);
}

// ------------------------------------------------------------------------------------------------- L1, L3: parsers

TEST(secreview_l1_a_script_archive_entry_inside_the_table_is_refused) {
    std::string d(32 + 24 + 8, '\0');
    d.replace(0, 4, "BND3");
    d[12] = 0x2E;
    d[13] = 1;
    d[19] = 1;                 // one entry
    d[32 + 7] = 4;             // size 4, offset 0: inside the header
    d[32 + 19] = 64;           // the name
    d += "a";
    d.push_back('\0');
    const auto r = bnd3_read(d);
    CHECK(!r.ok());
    if (!r.ok()) CHECK(!bnd3_replace(d, {{"a", "zz"}}).ok());
}

TEST(secreview_l3_a_dcx_header_cannot_ask_for_more_memory_than_its_table_explains) {
    auto make = [](uint32_t usize, uint32_t last) {
        desmm::Bytes d(0x4C + 0x24 + 16, 0);
        auto tag = [&](size_t o, const char* s) { std::copy(s, s + 4, d.begin() + std::ptrdiff_t(o)); };
        auto be = [&](size_t o, uint32_t v) {
            for (int i = 0; i < 4; ++i) d[o + size_t(i)] = uint8_t(v >> (24 - 8 * i));
        };
        tag(0, "DCX");
        tag(0x18, "DCS");
        tag(0x24, "DCP");
        tag(0x28, "EDGE");
        tag(0x44, "DCA");
        tag(0x4C, "EgdT");
        be(0x1C, usize);
        be(0x48, 0x2C + 16);
        be(0x54, 0x24);
        be(0x58, 16);
        be(0x5C, 0x10000);
        be(0x60, last);
        be(0x64, 0x24 + 16);
        be(0x68, 1);
        be(0x4C + 0x24 + 12, 1);
        return d;
    };
    for (const desmm::Bytes& d : {make(500u << 20, 16), make(16, 0xF0000000u), make(100u << 20, 100u << 20)}) {
        g_largest = 0;
        g_watch = true;
        const bool ok = art::dcx_decode(d).ok();
        g_watch = false;
        CHECK(!ok);
        CHECK(g_largest < (1u << 20));
    }
}

// ------------------------------------------------------------------------------------------------- L2: the report

TEST(secreview_l2_the_report_hides_the_windows_user_in_every_spelling) {
    const RedactSet set{"C:\\Users\\M\xC3\xA1rio Rocha", "C:\\Users\\MRIORO~1", "M\xC3\xA1rio Rocha"};
    for (const char* in : {
             "C:\\Users\\M\xC3\xA1rio Rocha\\mods",
             "c:/users/m\xC3\xA1rio rocha/mods",
             "C:\\USERS\\M\xC3\x81RIO ROCHA\\mods",
             "C:\\\\Users\\\\M\xC3\xA1rio Rocha\\\\Downloads",
             "C:\\\\\\\\Users\\\\\\\\M\xC3\xA1rio Rocha",
             "\"C:\\/Users\\/M\\u00e1rio Rocha\\/x\"",
             "file:///C:/Users/M%C3%A1rio%20Rocha/x",
             "C:\\Users\\MRIORO~1\\AppData",
             "c:\\users\\mrioro~1\\appdata",
             "D:\\Backup\\M\xC3\xA1rio Rocha\\mods",
             "E:/old/m\xC3\xA1rio rocha",
             "made by M\xC3\xA1rio Rocha.",
         }) {
        std::string out = redact_user(in, set);
        std::string low = out;
        for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
        const bool clean = low.find("rio rocha") == std::string::npos && low.find("rocha") == std::string::npos && low.find("mrioro") == std::string::npos;
        if (!clean) testing::report_failure(__FILE__, __LINE__, std::string("not redacted: ") + in + " -> " + out);
    }
    CHECK_EQ(redact_user("C:\\Users\\M\xC3\xA1rio Rocha\\mods", set), std::string("%USERPROFILE%\\mods"));
    // a user with an ordinary word as name: only in a path under Users, not in every sentence
    const RedactSet plain{"C:\\Users\\user", "", "user"};
    CHECK_EQ(redact_user("the user picked D:\\Users\\user\\x", plain), std::string("the user picked D:\\Users\\%USERNAME%\\x"));
}

// ------------------------------------------------------------------------------------------------- M3: links

#ifdef DESMM_TEST_HAS_UI
namespace {

struct LinkRig {
    FixtureBackend fb{Fixture::Library};
    Localizer loc;
    std::unique_ptr<App> app;
    LinkRig() {
        loc.set_fallback("en");
        loc.load_dir(fs::path(DESMM_SOURCE_DIR) / "assets" / "lang");
        fb.set_nexus_account(true, true);
        AppSettings settings;
        settings.setup_done = true;                      // the library, not the first-run screen
        app = std::make_unique<App>(fb, loc, settings, Platform{}, true);
        app->start();
        settle();
    }
    void settle() {
        for (int i = 0; i < 20; ++i) app->update(0.5);
    }
    void link(const std::string& l) {
        app->on_nxm_link(l);
        settle();
    }
    void act(const std::string& a) {
        app->dispatch(a);
        settle();
    }
    ModalKind modal() { return app->state().modal.kind; }
};

const std::string kA = "nxm://demonssouls/mods/1377/files/13771?key=a&expires=9999999999";
const std::string kB = "nxm://demonssouls/mods/555/files/7?key=b&expires=9999999999";

}  // namespace

TEST(secreview_m3_a_link_nobody_asked_for_installs_nothing_until_confirmed) {
    LinkRig r;
    r.link(kA);
    CHECK(r.fb.last_nexus_link.empty());
    CHECK(r.modal() == ModalKind::NxmConfirm);
    CHECK(!r.app->state().modal.install_name.empty());
    CHECK(!r.app->state().modal.input.empty());          // the file's name
    r.act("nxmok");
    CHECK_EQ(r.fb.last_nexus_link, kA);
    CHECK(r.modal() == ModalKind::None);
}

TEST(secreview_m3_cancel_drops_the_link) {
    LinkRig r;
    r.link(kA);
    r.act("close");
    r.act("nxmok");                                      // a late click does nothing
    CHECK(r.fb.last_nexus_link.empty());
    CHECK(r.modal() == ModalKind::None);
}

TEST(secreview_m3_a_second_link_never_changes_the_question_on_screen) {
    LinkRig r;
    r.link(kA);
    const std::string shown = r.app->state().modal.arg;
    r.link(kB);
    CHECK_EQ(r.app->state().modal.arg, shown);
    r.act("nxmok");
    CHECK_EQ(r.fb.last_nexus_link, kA);
    CHECK(r.modal() == ModalKind::NxmConfirm);           // then the next one is asked about
    r.act("close");
    CHECK_EQ(r.fb.last_nexus_link, kA);
}

TEST(secreview_m3_a_link_waits_for_an_open_dialog) {
    LinkRig r;
    r.act("about");
    r.link(kA);
    CHECK(r.modal() == ModalKind::About);
    r.act("close");
    CHECK(r.modal() == ModalKind::NxmConfirm);
    CHECK(r.fb.last_nexus_link.empty());
}

TEST(secreview_m3_the_link_the_player_is_waiting_for_needs_no_question_once) {
    LinkRig r;
    r.app->mutable_state().ex.waiting.insert("nexus-1377");
    r.link(kA);
    CHECK_EQ(r.fb.last_nexus_link, kA);
    CHECK(r.modal() == ModalKind::None);
    r.fb.last_nexus_link.clear();
    r.link(kA);                                          // the same page again: nothing is waiting any more
    CHECK(r.fb.last_nexus_link.empty());
    CHECK(r.modal() == ModalKind::NxmConfirm);
    r.act("close");
    r.app->mutable_state().ex.waiting.insert("nexus-1377");
    r.link(kB);                                          // waiting for another mod
    CHECK(r.fb.last_nexus_link.empty());
    CHECK(r.modal() == ModalKind::NxmConfirm);
}
#endif

// --- 2027-01: text and lists from outside that were made to take for ever -----------------------------------------------

namespace {
double seconds_of(const std::function<void()>& fn) {
    const auto a = std::chrono::steady_clock::now();
    fn();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count();
}
std::string times(const std::string& s, size_t n) {
    std::string o;
    for (size_t i = 0; i < n; ++i) o += s;
    return o;
}
}  // namespace

TEST(secreview_hostile_page_text_is_read_in_a_moment) {
    for (const char* piece : {"[img]", "[", "<", "<a", "&#", "[b", "[video][img]"})
        CHECK(seconds_of([&] { markup_to_text(times(piece, 400000)); }) < 1.0);
    CHECK_EQ(markup_to_text("a[img]x[/img]b[IMG]y[/Img]c"), std::string("abc"));
    CHECK_EQ(markup_to_text("a[img]b[img]c"), std::string("abc"));
    const std::string cut = markup_to_text(times("\xC3\xA1", 150000));   // the cut never leaves half a letter
    CHECK(is_valid_utf8(cut));
}

TEST(secreview_hostile_readme_is_read_in_a_moment) {
    CHECK(seconds_of([&] { readme_media(times("<img src=\"", 200000), "o/m"); }) < 1.0);
    CHECK(seconds_of([&] { readme_media(times("<img ", 200000) + ">", "o/m"); }) < 1.0);
    const auto v = readme_media("<img " + std::string(9000, 'x') + "<img src=\"https://raw.githubusercontent.com/o/m/main/one.png\">", "o/m");
    CHECK_EQ(v.size(), size_t(1));   // what comes after is still found
}

TEST(secreview_a_catalog_full_of_rules_does_not_slow_the_library) {
    CatalogData cat;
    for (int i = 0; i < 5000; ++i) {
        CatalogEntry e;
        e.id = "m" + std::to_string(i);
        e.name = "Mod " + std::to_string(i);
        for (int k = 1; k <= 50; ++k) {
            e.contains.push_back("m" + std::to_string((i + k) % 5000));
            e.conflicts.push_back("m" + std::to_string((i + 50 + k) % 5000));
        }
        cat.entries.push_back(std::move(e));
    }
    std::vector<InstalledMod> mods;
    for (int i = 0; i < 200; ++i) mods.push_back({"Mod " + std::to_string(i), ""});
    CHECK(seconds_of([&] { find_incompatible(mods, catalog_incompatible(cat)); }) < 1.0);
}
