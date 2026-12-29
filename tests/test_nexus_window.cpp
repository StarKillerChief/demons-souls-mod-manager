// SPDX-License-Identifier: MIT
// The Nexus download window (docs/requirements.md). The queue and the flow run against a fake Nexus and a fake window.
// The real WebView2 window is only driven against a page served on 127.0.0.1, far off the desktop, with a temporary
// profile. Nothing here contacts Nexus, opens a browser or shows a dialog.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#endif

#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

#include "desmm/platform.hpp"
#include "desmm/collection.hpp"
#include "fake_nexus.hpp"
#include "ui/views_requirements.hpp"
#include "ui/update_service.hpp"
#include "ui/nexus_flow.hpp"
#include "ui/nexus_window_logic.hpp"
#include "ui/nexus_window_win32.hpp"
#ifdef DESMM_TEST_HAS_UI
#include "ui/app.hpp"
#include "ui/backend_core.hpp"
#endif

using namespace desmm::ui;

namespace {

fs::path source_dir() { return path_from_utf8(DESMM_SOURCE_DIR); }

Localizer strings(const char* lang = "en") {
    Localizer l;
    l.set_fallback("en");
    l.load_dir(source_dir() / "assets" / "lang");
    l.set_language(lang);
    return l;
}

struct FakeWindow final : INexusWindow {
    struct Seen {
        INexusWindowEvents* events = nullptr;
        bool open = false, can_open = true;
        int opened = 0;
        std::vector<std::string> pages;
        NexusView view;
        std::vector<PadButton> pads;
        std::vector<float> sticks;
    };
    explicit FakeWindow(Seen& s) : seen(s) {}
    Seen& seen;
    bool open(const NexusView& v) override {
        if (!seen.can_open) return false;
        seen.open = true;
        ++seen.opened;
        seen.view = v;
        return true;
    }
    void navigate(const std::string& url) override { seen.pages.push_back(url); }
    void set_view(const NexusView& v) override { seen.view = v; }
    void close() override { seen.open = false; }
    bool is_open() const override { return seen.open; }
    void pad_button(PadButton b, bool down, PadFamily) override {
        if (down) seen.pads.push_back(b);
    }
    void pad_axis(PadAxis, float v, PadFamily) override { seen.sticks.push_back(v); }
};

NexusFilePick pick(int64_t file_id) {
    NexusFilePick p;
    p.file_id = file_id;
    return p;
}

std::string page_of(int64_t mod) { return "https://www.nexusmods.com/demonssouls/mods/" + std::to_string(mod) + "?tab=files&file_id=" + std::to_string(mod * 10); }
std::string cdn_of(const std::string& name) { return "https://supporter-files.nexus-cdn.com/2952/" + name + "?md5=secretsecret&expires=1&user_id=42"; }
std::string disposition_of(const std::string& name) { return "attachment; filename=\"" + name + "\""; }

// A flow over the fake Nexus: operations run at once, the window and the browser are recorders.
struct FlowRig {
    Rig r;
    Localizer loc = strings();
    FakeWindow::Seen win;
    std::unique_ptr<RequirementQueue> q;
    std::unique_ptr<NexusFlow> flow;
    std::vector<std::string> browser, log;
    std::vector<NexusFlowEnd> ends;
    std::vector<NexusStop> stops;
    bool hold = false;             // an operation waits in `held` instead of running at once
    std::function<void()> held;
    bool no_factory = false;
    fs::path profile;   // the window's own browser data; empty = the flow is not told
    fs::path received() const { return r.m->where().manager_dir / "nexus-downloads"; }

    FlowRig() {
        r.chain();
        r.net.refuse = {101, 102, 103};
    }
    void make() {
        QueueOptions o;
        o.downloads_dir = r.downloads();
        flow.reset();
        q = std::make_unique<RequirementQueue>(*r.m, o);
        NexusFlowDeps d;
        d.queue = q.get();
        d.loc = &loc;
        d.download_dir = received();
        d.profile_dir = profile;
        if (!no_factory)
            d.make_window = [this](INexusWindowEvents& e) {
                win.events = &e;
                return std::make_unique<FakeWindow>(win);
            };
        d.run = [this](std::function<void(const OpContext&)> op, std::function<void()> after) {
            const auto go = [op = std::move(op), after = std::move(after)] {
                op(OpContext{});
                after();
            };
            if (hold) held = go;
            else go();
        };
        d.open_browser = [this](const std::string& u) { browser.push_back(u); };
        d.ended = [this](NexusFlowEnd e, const QueueState&) {
            ends.push_back(e);
            stops.push_back(flow->stopped());
        };
        d.log = [this](const std::string& l) { log.push_back(l); };
        flow = std::make_unique<NexusFlow>(std::move(d));
    }
    void want(int64_t mod) {
        if (!flow) make();
        NexusInstallRequest rq;
        rq.mod_id = mod;
        rq.mod_name = "Mod " + std::to_string(mod);
        CHECK_OK(queue_manual_downloads(*r.m, *q, {rq}));
        (void)q->run();
        flow->resume();
    }
    // the player clicks Slow download on the page and the file arrives
    bool deliver(int64_t mod) {
        const std::string name = r.net.file_name(mod), data = r.net.zip_of(mod);
        fs::path to;
        if (!flow->on_download_start(cdn_of(name), disposition_of(name), int64_t(data.size()), &to)) return false;
        flow->on_download_progress(data.size() / 2, int64_t(data.size()));
        th::write_file(to, data);
        flow->on_download_done(to);
        return true;
    }
};

}  // namespace

// ------------------------------------------------------------------------------------------------------------- the rules

TEST(nexus_window_only_nexus_pages_load) {
    auto v = [](const char* u, bool click = false) { return nexus_navigation_verdict(u, click); };
    CHECK(v("https://www.nexusmods.com/demonssouls/mods/8") == NavVerdict::Load);
    CHECK(v("https://users.nexusmods.com/auth/sign_in?redirect_url=x") == NavVerdict::Load);
    CHECK(v("https://nexusmods.com/") == NavVerdict::Load);
    CHECK(v("HTTPS://WWW.NexusMods.COM./a") == NavVerdict::Load);
    CHECK(v("https://supporter-files.nexus-cdn.com/1/a.zip?md5=x") == NavVerdict::DownloadOnly);
    CHECK(v("nxm://demonssouls/mods/8/files/80?key=k&expires=1") == NavVerdict::Nxm);
    for (const char* bad : {"http://www.nexusmods.com/", "https://evilnexusmods.com/", "https://www.nexusmods.com.evil.example/", "https://evil.example/www.nexusmods.com",
                            "https://www.nexusmods.com@evil.example/", "https://evil.example\\@www.nexusmods.com/", "https://www.nexusmods.com:8443/",
                            "https://accounts.google.com/o/oauth2", "http://127.0.0.1/", "file:///C:/x", "data:text/html,x", "javascript:alert(1)", "ms-settings:", ""}) {
        CHECK(v(bad) == NavVerdict::Drop);
    }
    CHECK(v("https://example.org/ad", true) == NavVerdict::External);
    CHECK(v("http://example.org/ad", true) == NavVerdict::External);
    CHECK(v("file:///C:/x", true) == NavVerdict::Drop);
    CHECK(nexus_download_allowed("https://cf-files.nexusmods.com/cdn/1.zip"));
    CHECK(nexus_download_allowed("https://premium-files.nexus-cdn.com/a.zip"));
    CHECK(!nexus_download_allowed("https://evil.example/a.zip"));
    CHECK(!nexus_download_allowed("http://www.nexusmods.com/a.zip"));
    CHECK(is_sign_in_address("https://users.nexusmods.com/auth/sign_in"));
    CHECK(!is_sign_in_address("https://www.nexusmods.com/demonssouls/mods/8"));
    CHECK(!is_sign_in_address("https://users.example.com/auth/sign_in"));
    CHECK(is_mod_page(page_of(8), 8));
    CHECK(!is_mod_page(page_of(88), 8));
}

TEST(nexus_window_logs_keep_host_path_and_file_id_only) {
    CHECK_EQ(redact_address("https://www.nexusmods.com/demonssouls/mods/8?tab=files&file_id=80&key=SECRET#frag"), std::string("https://www.nexusmods.com/demonssouls/mods/8?file_id=80"));
    CHECK_EQ(redact_address(cdn_of("a.zip")), std::string("https://supporter-files.nexus-cdn.com/2952/a.zip"));
    CHECK_EQ(redact_address("nxm://demonssouls/mods/8/files/80?key=SECRET&expires=9&user_id=1"), std::string("nxm://demonssouls/mods/8/files/80"));
    CHECK_EQ(redact_address("https://user:pass@host.example/p?file_id=1x"), std::string("https://host.example/p"));
    CHECK_EQ(redact_address("data:text/html,SECRET"), std::string("data:"));
}

TEST(nexus_window_file_names_never_carry_a_path) {
    CHECK_EQ(safe_file_name("..\\..\\Windows\\evil.zip"), std::string("evil.zip"));
    CHECK_EQ(safe_file_name("../../x/y.zip"), std::string("y.zip"));
    CHECK_EQ(safe_file_name(".."), std::string());
    CHECK_EQ(safe_file_name("a:b*c?.zip"), std::string("a_b_c_.zip"));
    CHECK_EQ(safe_file_name("con.zip"), std::string("_con.zip"));
    CHECK_EQ(safe_file_name("COM1"), std::string("_COM1"));
    CHECK_EQ(safe_file_name("name.zip. . "), std::string("name.zip"));
    CHECK_EQ(safe_file_name("a\nb\x01.zip"), std::string("ab.zip"));
    CHECK_EQ(safe_file_name("x\xE2\x80\xAEpiz.exe"), std::string("xpiz.exe"));
    const std::string longer = safe_file_name(std::string(400, 'n') + ".zip");
    CHECK(longer.size() == 150 && longer.substr(146) == ".zip");
    CHECK_EQ(download_file_name("attachment; filename=\"A;B (x).zip\"", "https://h.nexusmods.com/z"), std::string("A;B (x).zip"));
    CHECK_EQ(download_file_name("attachment; filename=plain.zip; size=3", ""), std::string("plain.zip"));
    CHECK_EQ(download_file_name("attachment; filename=\"old.zip\"; filename*=UTF-8''Mod%20%C3%A9.zip", ""), std::string("Mod \xC3\xA9.zip"));
    CHECK_EQ(download_file_name("attachment; filename=\"..%5C..%5Ca.zip\"; filename*=UTF-8''..%2F..%2Fb.zip", ""), std::string("b.zip"));
    CHECK_EQ(download_file_name("", "https://h.nexus-cdn.com/2952/Mod%20A-8-1.zip?md5=1"), std::string("Mod A-8-1.zip"));
    CHECK_EQ(download_file_name("", "https://h.nexus-cdn.com/a/%2E%2E%5Cevil.exe"), std::string("evil.exe"));
    CHECK_EQ(download_file_name("inline", "https://h.nexus-cdn.com/"), std::string());
    CHECK(download_name_ok("Mod.zip", "mod.zip") && download_name_ok("Mod.zip", "Mod (1).zip"));
    CHECK(!download_name_ok("Mod.zip", "Other.zip") && !download_name_ok("Mod.zip", "") && !download_name_ok("", "Mod.zip"));
    CHECK(download_size_ok(100, 0, 100) && download_size_ok(2048, 1023, 3000));
    CHECK(!download_size_ok(100, 0, 101) && !download_size_ok(0, 0, 0));
}

// ------------------------------------------------------------------------------------------------------------- the flow

TEST(nexus_window_opens_dependencies_first_and_closes_after_the_last_file) {
    FlowRig t;
    t.want(101);
    CHECK_EQ(t.win.opened, 1);
    CHECK_EQ(t.win.pages, std::vector<std::string>({page_of(103)}));
    CHECK(t.win.view.heading == "Click Slow download" && t.win.view.sub.find("opens the next one") != std::string::npos);
    CHECK_EQ(t.win.view.rows.size(), size_t(3));
    CHECK(t.win.view.rows[0].tone == RowTone::Waiting && t.win.view.rows[1].tone == RowTone::Queued);
    CHECK(t.deliver(103));
    CHECK_EQ(t.win.pages.back(), page_of(102));
    CHECK(t.win.view.rows[0].tone == RowTone::Done);
    CHECK(t.deliver(102));
    CHECK(t.win.view.sub.find("last file") != std::string::npos);
    CHECK(t.ends.empty());
    CHECK(t.deliver(101));
    CHECK(!t.win.open && !t.flow->active());
    CHECK(t.ends == std::vector<NexusFlowEnd>({NexusFlowEnd::Finished}));
    CHECK_EQ(t.win.pages.size(), size_t(3));
    CHECK(t.browser.empty());
    CHECK_EQ(t.r.order(), std::vector<std::string>({"Mod 101", "Mod 102", "Mod 103"}));   // each above what it needs
    CHECK(th::list_dir(t.received()).empty());                                            // installed copies are not kept
    for (const std::string& line : t.log) CHECK(line.find("secret") == std::string::npos && line.find("user_id") == std::string::npos);
}

TEST(nexus_window_never_appears_when_the_api_serves_the_files) {
    FlowRig t;
    t.r.net.premium = true;
    t.want(101);
    CHECK_EQ(t.win.opened, 0);
    CHECK(t.ends == std::vector<NexusFlowEnd>({NexusFlowEnd::Finished}));
    CHECK_EQ(t.r.order().size(), size_t(3));
}

TEST(nexus_window_does_not_accept_another_name_or_size) {
    FlowRig t;
    t.want(103);
    const std::string name = t.r.net.file_name(103), data = t.r.net.zip_of(103);
    fs::path to;
    CHECK(!t.flow->on_download_start(cdn_of("setup.exe"), disposition_of("setup.exe"), int64_t(data.size()), &to));
    CHECK(to.empty() && t.win.view.warning && t.win.view.sub.find("setup.exe") != std::string::npos && t.win.view.sub.find(name) != std::string::npos);
    CHECK(!t.flow->on_download_start(cdn_of(name), disposition_of(name), int64_t(data.size()) + 1, &to));
    CHECK(t.win.view.warning);
    // the size is only known at the end: the file is removed, not installed, and the page is shown again
    CHECK(t.flow->on_download_start(cdn_of(name), disposition_of(name), -1, &to));
    th::write_file(to, data + "more");
    const size_t pages = t.win.pages.size();
    t.flow->on_download_done(to);
    CHECK(!fs::exists(to) && t.r.order().empty());
    CHECK(t.win.open && t.win.view.warning && t.win.pages.size() == pages + 1);
    // an interrupted download is removed and said
    CHECK(t.flow->on_download_start(cdn_of(name), disposition_of(name), -1, &to));
    th::write_file(to, "half");
    t.flow->on_download_interrupted(to);
    CHECK(!fs::exists(to) && t.win.view.sub.find("stopped") != std::string::npos);
    CHECK(t.deliver(103));
    CHECK_EQ(t.r.order().size(), size_t(1));
}

TEST(nexus_window_close_keeps_the_queue_and_resumes_after_a_restart) {
    FlowRig t;
    t.r.mod(200);
    t.r.net.refuse.insert(200);
    t.want(101);
    CHECK(t.deliver(103));
    t.flow->on_close();
    CHECK(!t.win.open && !t.flow->active() && t.q->state().paused);
    CHECK(t.ends == std::vector<NexusFlowEnd>({NexusFlowEnd::Later}));
    CHECK_EQ(t.r.order().size(), size_t(1));
    CHECK(fs::exists(t.r.m->where().manager_dir / "requirements" / "queue.json"));
    t.make();   // the program was closed and opened again
    t.win.pages.clear();
    t.flow->resume();
    CHECK_EQ(t.win.pages, std::vector<std::string>({page_of(102)}));
    // another Install meanwhile: both are queued, nothing is lost
    t.flow->on_close();
    t.want(200);
    const QueueState s = t.q->state();
    CHECK_EQ(s.items.size(), size_t(3));
    CHECK(s.items[0].mod_id == 102 && s.items[1].mod_id == 101 && s.items[2].mod_id == 200);
    CHECK(t.deliver(102) && t.deliver(101) && t.deliver(200));
    CHECK(t.ends.back() == NexusFlowEnd::Finished);
    CHECK_EQ(t.r.order().size(), size_t(4));
}

TEST(nexus_window_closed_on_a_single_mod_forgets_it) {
    FlowRig t;
    t.r.mod(200);
    t.r.net.refuse.insert(200);
    t.want(200);
    CHECK_EQ(t.win.view.close, std::string("Close"));
    t.flow->on_close();
    CHECK(t.ends == std::vector<NexusFlowEnd>({NexusFlowEnd::Closed}));
    CHECK(!t.q->state().active && !t.win.open);
    t.want(103);   // the next Install does not bring it back
    CHECK_EQ(t.q->state().items.size(), size_t(1));
}

TEST(nexus_window_asks_before_a_download_is_cancelled) {
    for (const bool alone : {true, false}) {
        FlowRig t;
        t.want(alone ? 103 : 101);   // 101 needs 103 and 102
        const int64_t mod = 103;
        const std::string name = t.r.net.file_name(mod), data = t.r.net.zip_of(mod);
        fs::path to;
        CHECK(!t.win.view.asking());
        CHECK(t.flow->on_download_start(cdn_of(name), disposition_of(name), int64_t(data.size()), &to));
        t.flow->on_close();
        CHECK(t.win.open && t.ends.empty() && t.win.view.asking());
        CHECK_EQ(t.win.view.ask_title, std::string("Cancel the download?"));
        CHECK(t.win.view.hint_scroll.empty() && t.win.view.ask_keep == "Keep downloading");
        CHECK((t.win.view.ask_body.find("queue") != std::string::npos) == !alone);
        t.flow->on_close();   // once more changes nothing
        CHECK(t.win.open && t.win.view.asking());
        t.flow->on_ask(false);
        CHECK(t.win.open && !t.win.view.asking() && t.win.view.heading.find("Downloading") == 0);
        t.flow->on_download_progress(data.size() / 2, int64_t(data.size()));
        // it arrives while the question is there: nothing is left to ask
        if (alone) {
            t.flow->on_close();
            th::write_file(to, data);
            t.flow->on_download_done(to);
            CHECK(t.ends == std::vector<NexusFlowEnd>({NexusFlowEnd::Finished}) && !t.win.open);
            CHECK_EQ(t.r.order().size(), size_t(1));
            continue;
        }
        t.flow->on_close();
        t.flow->on_ask(true);
        CHECK(!t.win.open && t.ends == std::vector<NexusFlowEnd>({NexusFlowEnd::Later}));
        CHECK(t.stops == std::vector<NexusStop>({NexusStop::Download}) && t.flow->stopped() == NexusStop::None);
        CHECK(t.q->state().active && t.r.order().empty());
        t.flow->resume();   // the queue is still there
        CHECK(t.win.open && t.deliver(103) && t.deliver(102) && t.deliver(101));
        CHECK_EQ(t.r.order().size(), size_t(3));
    }
}

TEST(nexus_window_cancelling_the_installation_really_stops_it) {
    for (const bool alone : {true, false})
        for (const bool stop : {true, false}) {
            FlowRig t;
            t.want(alone ? 103 : 101);
            const std::string name = t.r.net.file_name(103), data = t.r.net.zip_of(103);
            fs::path to;
            CHECK(t.flow->on_download_start(cdn_of(name), disposition_of(name), int64_t(data.size()), &to));
            th::write_file(to, data);
            t.hold = true;   // the worker is slow
            t.flow->on_download_done(to);
            CHECK(t.win.view.heading.find("Installing") == 0);
            t.flow->on_close();
            CHECK_EQ(t.win.view.ask_title, std::string("Cancel the installation?"));
            t.flow->on_ask(stop);
            CHECK(!t.win.view.asking() && t.win.open);
            CHECK((t.win.view.heading.find("Cancelling") == 0) == stop);
            t.hold = false;
            t.held();
            CHECK_EQ(t.r.order().size(), size_t(stop ? 0 : 1));
            CHECK(!fs::exists(to));
            if (!stop) continue;
            CHECK(!t.win.open && t.stops == std::vector<NexusStop>({NexusStop::Install}));
            CHECK(t.ends == std::vector<NexusFlowEnd>({alone ? NexusFlowEnd::Closed : NexusFlowEnd::Later}));
            CHECK_EQ(t.q->state().active, !alone);
            t.want(103);   // asked for again, it goes in
            CHECK(t.deliver(103));
            CHECK_EQ(t.r.order().size(), size_t(1));
        }
}

TEST(nexus_window_giving_up_at_the_version_question_deletes_the_file) {
    for (const bool alone : {true, false}) {
        FlowRig t;
        t.r.mod(300);
        t.r.net.refuse.insert(300);
        t.r.net.variants.insert(300);
        t.want(300);
        if (!alone) {
            t.flow->on_close();
            t.want(300), t.want(103);
        }
        CHECK(t.deliver(300));
        CHECK(t.ends.back() == NexusFlowEnd::NeedsVariant);
        const fs::path file = t.received() / path_from_utf8(t.r.net.file_name(300));
        CHECK(fs::exists(file));
        t.flow->give_up_current();
        CHECK(!fs::exists(file) && t.r.order().empty());
        if (alone) {
            CHECK(t.ends.back() == NexusFlowEnd::Cancelled && !t.q->state().active);
            continue;
        }
        CHECK(t.win.open);   // the other mod goes on
        CHECK(t.deliver(103));
        CHECK(t.ends.back() == NexusFlowEnd::Finished);
        CHECK_EQ(t.r.order(), std::vector<std::string>({"Mod 103"}));
    }
}

TEST(nexus_window_removes_forgotten_downloads_when_it_starts) {
    FlowRig t;
    fs::create_directories(t.received());
    th::write_file(t.received() / "old.zip", "left by an older run");
    t.want(103);
    CHECK(th::list_dir(t.received()).empty());
}

TEST(nexus_window_falls_back_to_the_browser_and_still_installs) {
    for (int how = 0; how < 3; ++how) {   // no factory, a window that cannot be made, a page that fails
        FlowRig t;
        t.no_factory = how == 0;
        t.win.can_open = how != 1;
        t.want(102);
        if (how == 2) {
            t.flow->on_failed("the page did not load");
            t.flow->on_failed("again");
        }
        CHECK(!t.win.open && t.flow->fallback() && t.flow->active());
        CHECK(t.ends == std::vector<NexusFlowEnd>({NexusFlowEnd::Fallback}));
        CHECK_EQ(t.browser, std::vector<std::string>({page_of(103)}));
        t.r.arrive(103);   // saved by the browser in Downloads
        for (int k = 0; k < 3 && t.browser.size() < 2; ++k) t.flow->tick();
        CHECK_EQ(t.browser, std::vector<std::string>({page_of(103), page_of(102)}));
        t.r.arrive(102);
        for (int k = 0; k < 3 && t.flow->active(); ++k) t.flow->tick();
        CHECK(t.ends.back() == NexusFlowEnd::Finished);
        CHECK_EQ(t.r.order().size(), size_t(2));
        CHECK(fs::exists(t.r.downloads() / path_from_utf8(t.r.net.file_name(103))));   // the player's files stay
    }
}

TEST(nexus_window_asks_for_the_account_before_the_first_mod) {
    FlowRig t;
    t.profile = t.r.m->where().manager_dir / "nexus-browser";
    fs::create_directories(t.profile);
    t.want(103);
    CHECK_EQ(t.win.pages, std::vector<std::string>({sign_in_address(page_of(103))}));   // the sign-in first, never the mod's page
    CHECK(t.win.view.heading == "Sign in to your Nexus account" && t.win.view.sub.find("Mod 103") != std::string::npos);
    t.flow->on_address("https://users.nexusmods.com/auth/sign_in?redirect_url=x");
    CHECK(t.win.view.heading == "Sign in to your Nexus account");
    t.flow->on_address(page_of(103));   // Nexus went on to the mod by itself: not loaded twice
    CHECK_EQ(t.win.pages.size(), size_t(1));
    CHECK(t.win.view.heading == "Click Slow download");
    CHECK(t.deliver(103));
    CHECK_EQ(th::read_file(t.profile / "signed-in"), std::string("1"));
    t.want(102);   // another day, still in: straight to the mod
    CHECK_EQ(t.win.pages.back(), page_of(102));
    t.flow->on_address("https://users.nexusmods.com/auth/sign_in");   // the sign-in was gone and the site says so: the window follows at once
    CHECK(t.win.view.heading == "Sign in to your Nexus account");
    t.flow->on_address(page_of(102));
    CHECK(t.deliver(102));
    fs::remove_all(t.profile);   // signing out forgets it
    fs::create_directories(t.profile);
    t.want(101);
    CHECK_EQ(t.win.pages.back(), sign_in_address(page_of(101)));
    t.flow->on_address("https://users.nexusmods.com/account/security");   // already in: Nexus shows the account's page instead
    CHECK_EQ(t.win.pages.back(), page_of(101));
}

TEST(nexus_window_takes_the_controller_while_it_is_open) {
    CHECK_EQ(sign_in_address("https://www.nexusmods.com/a?b=1&c=2"), std::string("https://users.nexusmods.com/auth/sign_in?redirect_url=https%3A%2F%2Fwww.nexusmods.com%2Fa%3Fb%3D1%26c%3D2"));
    CHECK(!is_sign_in_address("https://users.nexusmods.com/account/security") && is_sign_in_address("https://users.nexusmods.com/register"));
    FlowRig t;
    t.want(103);
    t.flow->pad_button(PadButton::South, true, PadFamily::PS5);
    t.flow->pad_axis(PadAxis::LeftX, 0.5f, PadFamily::PS5);
    CHECK(t.win.pads == std::vector<PadButton>({PadButton::South}) && t.win.sticks.size() == 1);
    t.flow->on_close();
    t.flow->pad_button(PadButton::East, true, PadFamily::PS5);
    CHECK_EQ(t.win.pads.size(), size_t(1));
    float x = 1, y = 1;
    pointer_speed(0.1f, 0.1f, x, y);
    CHECK(x == 0 && y == 0);   // a stick at rest
    pointer_speed(0.4f, 0, x, y);
    const float slow = x;
    pointer_speed(-1, 0, x, y);
    CHECK(slow > 0 && slow < 200 && x < -1200 && y == 0);
}

TEST(nexus_window_sign_in_links_and_the_footer) {
    FlowRig t;
    t.want(103);
    t.flow->on_address("https://users.nexusmods.com/auth/sign_in");
    CHECK(t.win.view.heading == "Sign in to your Nexus account" && t.win.view.rows[0].state == "Waiting for you to sign in");
    t.flow->on_address("https://www.nexusmods.com/");   // Nexus left the player on the front page
    CHECK_EQ(t.win.pages, std::vector<std::string>({page_of(103), page_of(103)}));
    t.flow->on_address(page_of(103));
    CHECK(t.win.view.heading == "Click Slow download" && t.win.pages.size() == 2);
    t.flow->on_open_in_browser();
    CHECK_EQ(t.browser, std::vector<std::string>({page_of(103)}));
    t.flow->on_open_external("file:///C:/Windows/notepad.exe");
    CHECK_EQ(t.browser.size(), size_t(1));
    CHECK(!t.flow->offer_link("nxm://demonssouls/mods/101/files/1010?key=abc&expires=4102444800"));
    CHECK(t.flow->offer_link("nxm://demonssouls/mods/103/files/1030?key=abc&expires=4102444800"));
    CHECK_EQ(t.r.order().size(), size_t(1));
    CHECK(t.ends == std::vector<NexusFlowEnd>({NexusFlowEnd::Finished}));
}

TEST(nexus_window_long_queues_and_every_string) {
    FlowRig t;
    t.make();
    QueueState s;
    s.active = true;
    s.items.resize(12);
    for (size_t i = 0; i < s.items.size(); ++i) {
        s.items[i].mod_id = int64_t(i + 1);
        s.items[i].mod_name = "Mod " + std::to_string(i + 1);
        s.items[i].state = i < 7 ? QueueItemState::Done : QueueItemState::NeedsManualDownload;
    }
    s.total = 12;
    s.done = 7;
    s.step = 8;
    const NexusView v = t.flow->view(s);
    CHECK_EQ(v.rows.size(), size_t(5));
    CHECK(v.rows[1].name == "8. Mod 8" && v.rows[1].tone == RowTone::Waiting && v.rows.back().name == "and 8 more");
    CHECK(t.loc.missing().empty());
    Localizer pt = strings("pt-BR");
    for (const std::string& k : t.loc.keys("en"))
        if (k.rfind("nxw.", 0) == 0) CHECK(pt.raw("pt-BR", k) != nullptr);
}

TEST(nexus_window_collection_leaves_refused_files_to_the_queue) {
    Rig author;
    author.net.premium = true;
    author.mod(101);
    NexusInstallRequest rq;
    rq.mod_id = 101;
    rq.mod_name = "Mod 101";
    rq.files = {pick(1010)};
    CHECK_OK(author.m->install_nexus(rq));
    auto c = author.m->export_collection("Mine", "me");
    CHECK_OK(c);
    Rig player;
    player.mod(101);
    player.net.refuse = {101};
    auto done = player.m->install_collection(c.value());
    CHECK_OK(done);
    CHECK_EQ(done->needs_website.size(), size_t(1));
    CHECK(done->needs_website[0].mod_id == 101 && done->needs_website[0].files.size() == 1 && done->needs_website[0].files[0].file_id == 1010);
}

// --------------------------------------------------------------------------------------------------- the window's parts

#ifdef _WIN32
TEST(nexus_window_chrome_fits_at_every_scale) {
    for (const char* lang : {"en", "pt-BR"}) {
        FlowRig t;
        t.loc = strings(lang);
        t.make();
        for (const char* pad : {"", "xbox", "ps"}) {
        QueueState s;
        s.active = true;
        s.items.resize(2);
        s.items[0].mod_name = "A requirement with a rather long name for one line of the list";
        s.items[1].mod_name = "Nome do mod";
        for (auto& i : s.items) i.state = QueueItemState::NeedsManualDownload;
        s.total = 2;
        s.step = 1;
        s.items[0].mod_name = "Mod B";
        for (float scale : {1.f, 1.25f, 1.5f, 2.f}) {
            for (int state = 0; state < 3; ++state) {
                t.flow->set_signing_in(state == 1);
                if (state == 2) t.flow->set_download(5u << 20, 19 << 20);
                else t.flow->clear_download();
                for (const auto& [w, h] : {std::pair<int, int>{880, 560}, {1180, 820}}) {
                    NexusView v = t.flow->view(s);
                    v.pad = pad;
                    v.pad_options = v.pad == "ps";
                    const ChromeImage img = render_nexus_chrome(v, "https://www.nexusmods.com/x", int(w * scale), int(h * scale), scale,
                                                                source_dir() / "assets" / "fonts", "page");
                    CHECK(!img.rgba.empty());
                    CHECK(img.fits);
                }
            }
        }
        }
    }
}
#endif

// ------------------------------------------------------------------------------------- the real window, 127.0.0.1 only

#if defined(_WIN32) && defined(DESMM_HAVE_WEBVIEW2)
namespace {

struct LocalSite {
    SOCKET listener = INVALID_SOCKET;
    int port = 0;
    std::thread thread;
    std::string file_body = std::string(20000, 'z');
    std::mutex mu;
    std::vector<std::string> requests;   // the request lines, for what a page reports back
    bool asked(const std::string& part) {
        std::lock_guard<std::mutex> lock(mu);
        return std::any_of(requests.begin(), requests.end(), [&](const std::string& r) { return r.find(part) != std::string::npos; });
    }

    LocalSite() {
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
        thread = std::thread([this] { serve(); });
    }
    ~LocalSite() {
        closesocket(listener);
        thread.join();
        WSACleanup();
    }
    std::string url(const std::string& path) const { return "http://127.0.0.1:" + std::to_string(port) + path; }
    void serve() {
        for (;;) {
            SOCKET c = accept(listener, nullptr, nullptr);
            if (c == INVALID_SOCKET) return;
            std::thread([this, c] {
                const DWORD wait = 3000;
                setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&wait), sizeof wait);
                char buf[4096];
                const int n = recv(c, buf, sizeof buf - 1, 0);
                if (n > 0) {
                    const std::string request(buf, size_t(n));
                    const std::string path = request.substr(0, request.find('\r'));
                    std::string type = "text/html", extra, body;
                    {
                        std::lock_guard<std::mutex> lock(mu);
                        requests.push_back(path);
                    }
                    if (path.find("/file") != std::string::npos) {
                        type = "application/octet-stream";
                        extra = "Content-Disposition: attachment; filename=\"..\\\\..\\\\Local Mod-1.zip\"\r\n";
                        body = file_body;
                    } else if (path.find("/page") != std::string::npos) {
                        // our own test page: leaves for another host and opens a pop-up without a click, then downloads
                        body = "<!doctype html><title>t</title><script>window.open('http://localhost:" + std::to_string(port) +
                               "/popup');location.href='http://localhost:" + std::to_string(port) +
                               "/elsewhere';setTimeout(function(){location.href='/file';},1500);</script>";
                    } else if (path.find("/hostile") != std::string::npos) {
                        // a page that tries, with no click, everything a page can ask of the window
                        const std::string other = "http://localhost:" + std::to_string(port);
                        body = "<!doctype html><title>h</title><a id='a' download='x.exe'>x</a><script>"
                               "function save(u){var a=document.getElementById('a');a.href=u;a.click();}"
                               "var s=[function(){window.open('nxm://demonssouls/mods/1/files/1?key=a&expires=1');},"
                               "function(){location.href='nxm://demonssouls/mods/999/files/1?key=b&expires=1';},"
                               "function(){location.href='desmm-test-nohandler:x';},"
                               "function(){location.href='file:///C:/Windows/win.ini';},"
                               "function(){location.href='data:text/html,<b>x</b>';},"
                               "function(){save('data:application/octet-stream,MZ');},"
                               "function(){save(URL.createObjectURL(new Blob(['MZ'])));},"
                               "function(){location.href='" + other + "/file';},"
                               "function(){var f=document.createElement('iframe');f.src='" + other + "/file';document.body.appendChild(f);},"
                               "function(){new Image().src='/done';}];"
                               "s.forEach(function(f,i){setTimeout(f,400*(i+1));});</script>";
                    } else {
                        body = "<!doctype html>other";
                    }
                    const std::string out = "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: " + type + "\r\n" + extra + "Content-Length: " + std::to_string(body.size()) +
                                            "\r\n\r\n" + body;
                    send(c, out.data(), int(out.size()), 0);
                }
                shutdown(c, SD_SEND);
                closesocket(c);
            }).detach();
        }
    }
};

struct Recorder final : INexusWindowEvents {
    fs::path folder;
    std::vector<std::string> addresses, external;
    std::string disposition, failed;
    int64_t total = -2;
    bool done = false, interrupted = false;
    fs::path file;
    void on_address(const std::string& u) override { addresses.push_back(u); }
    bool on_download_start(const std::string& u, const std::string& d, int64_t t, fs::path* target) override {
        disposition = d;
        total = t;
        file = folder / path_from_utf8(download_file_name(d, u));
        *target = file;
        return true;
    }
    void on_download_progress(uint64_t, int64_t) override {}
    void on_download_done(const fs::path&) override { done = true; }
    void on_download_interrupted(const fs::path&) override { interrupted = true; }
    void on_nxm(const std::string&) override {}
    void on_open_external(const std::string& u) override { external.push_back(u); }
    void on_open_in_browser() override {}
    void on_close() override {}
    void on_failed(const std::string& why) override { failed = why; }
};

template <class Done>
bool pump_until(Done done, int ms) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (!done()) {
        if (std::chrono::steady_clock::now() > end) return false;
        MSG m{};
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 20, QS_ALLINPUT);
    }
    return true;
}

}  // namespace

TEST(nexus_window_real_webview_against_a_local_page) {
    if (!webview_runtime_available()) {
        std::printf("    (no WebView2 runtime on this PC: not run)\n");
        return;
    }
    th::TempDir tmp;
    LocalSite site;
    Recorder seen;
    seen.folder = tmp.path() / "received";
    fs::create_directories(seen.folder);
    NexusWindowOptions o;
    o.profile_dir = tmp.path() / "profile";
    o.fonts_dir = source_dir() / "assets" / "fonts";
    o.off_screen = true;
    const std::string allowed = site.url("/");
    o.policy = [allowed](const std::string& url, bool click) {
        return url.rfind(allowed, 0) == 0 ? NavVerdict::Load : nexus_navigation_verdict(url, click);
    };
    o.download_allowed = [allowed](const std::string& url) { return url.rfind(allowed, 0) == 0; };
    std::vector<std::string> log;
    o.log = [&log](const std::string& l) { log.push_back(l); };
    auto window = make_webview_window(seen, o);
    CHECK(window != nullptr);
    FlowRig t;
    t.make();
    QueueState s;
    CHECK(window->open(t.flow->view(s)));
    window->navigate(site.url("/page"));
    CHECK(pump_until([&] { return seen.done || !seen.failed.empty() || seen.interrupted; }, 45000));
    CHECK_EQ(seen.failed, std::string());
    CHECK(seen.done);
    CHECK_EQ(seen.total, int64_t(site.file_body.size()));
    CHECK_EQ(path_to_utf8(seen.file.filename()), std::string("Local Mod-1.zip"));
    CHECK(seen.file.parent_path() == seen.folder && th::read_file(seen.file) == site.file_body);
    CHECK(!seen.addresses.empty() && seen.addresses.front() == site.url("/page"));
    for (const std::string& a : seen.addresses) CHECK(a.find("localhost") == std::string::npos);   // the other host never loaded
    CHECK(seen.external.empty());                                                                  // and no browser without a click
    DWORD front = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &front);
    CHECK(front != GetCurrentProcessId());   // the hidden window never took the desktop
    window->close();
    CHECK(!window->is_open());
    pump_until([] { return false; }, 1000);
    window.reset();
    // a runtime that is not there: the window says so instead of showing anything
    NexusWindowOptions none = o;
    none.runtime_folder = (tmp.path() / "no-runtime").wstring();
    auto missing = make_webview_window(seen, none);
    CHECK(!missing->open(t.flow->view(s)));
    // signing out of the window: its profile goes once the browser has let go of it
    bool cleared = false;
    for (int i = 0; i < 20 && !cleared; ++i) {
        cleared = clear_nexus_profile(o.profile_dir);
        if (!cleared) pump_until([] { return false; }, 500);
    }
    CHECK(cleared && !fs::exists(o.profile_dir));
}

TEST(secreview_webview_a_hostile_page_gets_nothing) {
    if (!webview_runtime_available()) {
        std::printf("    (no WebView2 runtime on this PC: not run)\n");
        return;
    }
    th::TempDir tmp;
    LocalSite site;
    struct Listening final : INexusWindowEvents {
        std::vector<std::string> links, external;
        int offered = 0;
        std::string failed;
        void on_address(const std::string&) override {}
        bool on_download_start(const std::string&, const std::string&, int64_t, fs::path*) override { return ++offered, false; }
        void on_download_progress(uint64_t, int64_t) override {}
        void on_download_done(const fs::path&) override {}
        void on_download_interrupted(const fs::path&) override {}
        void on_nxm(const std::string& l) override { links.push_back(l); }
        void on_open_external(const std::string& u) override { external.push_back(u); }
        void on_open_in_browser() override {}
        void on_close() override {}
        void on_failed(const std::string& why) override { failed = why; }
    } seen;
    NexusWindowOptions o;
    o.profile_dir = tmp.path() / "profile";
    o.fonts_dir = source_dir() / "assets" / "fonts";
    o.off_screen = true;
    const std::string allowed = site.url("/");
    o.policy = [allowed](const std::string& url, bool click) {
        return url.rfind(allowed, 0) == 0 ? NavVerdict::Load : nexus_navigation_verdict(url, click);
    };
    o.download_allowed = [allowed](const std::string& url) { return url.rfind(allowed, 0) == 0; };
    auto window = make_webview_window(seen, o);
    CHECK(window != nullptr);
    FlowRig t;
    t.make();
    QueueState s;
    CHECK(window->open(t.flow->view(s)));
    window->navigate(site.url("/hostile"));
    CHECK(pump_until([&] { return site.asked("/done") || !seen.failed.empty(); }, 45000));
    pump_until([] { return false; }, 1500);
    CHECK_EQ(seen.failed, std::string());
    CHECK_EQ(seen.offered, 0);              // no download from data:, blob: or another host (a frame included) reached the program
    CHECK(seen.external.empty());           // no browser and no other program without a click
    // a link from the page reaches the program as a link only; NexusFlow takes it solely for the awaited mod and file
    for (const std::string& l : seen.links) CHECK_EQ(l, std::string("nxm://demonssouls/mods/999/files/1?key=b&expires=1"));
    CHECK(seen.links.size() <= 2);
    window->close();
    pump_until([] { return false; }, 1000);
    window.reset();
    for (int i = 0; i < 20 && !clear_nexus_profile(o.profile_dir); ++i) pump_until([] { return false; }, 500);
}
#endif

// ------------------------------------------------------------------------------- the program: a collection end to end

#if defined(_WIN32) && defined(DESMM_TEST_HAS_UI)
void signed_in_before(Rig& r) { th::write_file(r.m->where().manager_dir / "nexus-browser" / "signed-in", "1"); }

TEST(nexus_window_app_takes_a_collection_through_the_window) {
    const ScopedProcessProbe no_game([](const std::string&) { return false; });   // whatever runs on this PC
    Rig author;
    author.net.premium = true;
    author.mod(101);
    author.mod(103);
    for (int64_t id : {103, 101}) {
        NexusInstallRequest rq;
        rq.mod_id = id;
        rq.mod_name = "Mod " + std::to_string(id);
        rq.files = {pick(id * 10)};
        CHECK_OK(author.m->install_nexus(rq));
    }
    CHECK_OK(author.m->move("Mod 101", MoveSpec{MoveSpec::Kind::ToIndex, 0}));   // the order the player must end with
    CHECK_EQ(author.order(), std::vector<std::string>({"Mod 101", "Mod 103"}));
    auto c = author.m->export_collection("Mine", "me");
    CHECK_OK(c);
    const std::string code = collection_to_code(c.value());
    CHECK(!code.empty());

    Rig p;
    p.mod(101);
    p.mod(103);
    p.net.refuse = {101};
    CoreBackendOptions bo;
    bo.locate.mods_dir = path_to_utf8(p.env.mods());
    bo.locate.data_dir = path_to_utf8(p.env.root / "data");
    bo.http = &p.net;
    bo.nexus_keys = &p.keys;
    bo.downloads = p.downloads();
    bo.nxm_root = "Software\\DesmmTestNoSuchKey";
    CoreBackend be(bo);
    th::write_file(path_from_utf8(be.manual_dir()) / "nexus-browser" / "signed-in", "1");   // not the first time
    Localizer loc = strings();
    FakeWindow::Seen win;
    Platform plat;
    plat.get_clipboard = [&code] { return code; };
    plat.nexus_window = [&win](INexusWindowEvents& e) {
        win.events = &e;
        return std::make_unique<FakeWindow>(win);
    };
    App app(be, loc, AppSettings{}, plat, true);
    auto settle = [&app] {
        for (int i = 0; i < 40; ++i) app.update(0.5);
    };
    app.dispatch("ctab|install");
    app.dispatch("cpaste");
    settle();
    app.dispatch("cplango");
    settle();
    CHECK(win.open);
    CHECK_EQ(win.pages, std::vector<std::string>({page_of(101)}));
    const std::string name = p.net.file_name(101), data = p.net.zip_of(101);
    fs::path to;
    CHECK(win.events->on_download_start(cdn_of(name), disposition_of(name), int64_t(data.size()), &to));
    CHECK(to.parent_path().filename() == "nexus-downloads");
    th::write_file(to, data);
    win.events->on_download_done(to);
    settle();
    CHECK(!win.open);
    CHECK_EQ(p.order(), std::vector<std::string>({"Mod 101", "Mod 103"}));   // the collection's order
}

// ------------------------------------------------------------------------------- versions, failures, updates, collections

TEST(nexus_window_asks_which_version_and_installs_it) {
    FlowRig t;
    t.r.mod(300);
    t.r.net.refuse.insert(300);
    t.r.net.variants.insert(300);
    t.want(300);
    CHECK(t.deliver(300));
    CHECK(t.ends == std::vector<NexusFlowEnd>({NexusFlowEnd::NeedsVariant}));
    CHECK(!t.win.open);
    const QueueState s = t.q->state();
    CHECK(s.items[0].state == QueueItemState::NeedsVariant && s.items[0].variants.size() == 2);
    CHECK(s.items[0].variant_sizes.size() == 2 && s.items[0].variant_sizes[0].files > 0 && s.items[0].variant_sizes[0].bytes > 0);   // the question shows them, not "0 files"
    CHECK(t.r.order().empty());
    t.flow->choose_variant(s.items[0].variants[1].first);
    CHECK(t.ends.back() == NexusFlowEnd::Finished);
    CHECK(fs::exists(t.r.env.mods() / "Mod 300" / "menu" / "b3000.tpf"));
    CHECK(!fs::exists(t.r.env.mods() / "Mod 300" / "menu" / "a3000.tpf"));
    CHECK(!fs::exists(t.received() / path_from_utf8(t.r.net.file_name(300))));
}

TEST(nexus_window_reports_an_install_that_failed_and_keeps_the_queue) {
    FlowRig t;
    t.r.mod(300);
    t.r.net.refuse.insert(300);
    t.r.net.bad.insert(300);
    t.want(300);
    CHECK(t.deliver(300));
    CHECK(t.ends == std::vector<NexusFlowEnd>({NexusFlowEnd::Failed}));
    CHECK(!t.win.open && !t.flow->active());
    const QueueState s = t.q->state();
    CHECK(s.failed && s.items[0].state == QueueItemState::Failed && !s.items[0].message.empty());
    CHECK(t.r.order().empty());
    CHECK(fs::exists(t.r.m->where().manager_dir / "requirements" / "queue.json"));
    CHECK(!fs::exists(t.received() / path_from_utf8(t.r.net.file_name(300))));   // damaged: of no use for another try
    // the file is right the next time: another try opens the page again and installs
    t.r.net.bad.clear();
    t.win.pages.clear();
    t.flow->resume();
    CHECK_EQ(t.win.pages, std::vector<std::string>({page_of(300)}));
    CHECK(t.deliver(300));
    CHECK(t.ends.back() == NexusFlowEnd::Finished);
    CHECK_EQ(t.r.order().size(), size_t(1));
}

TEST(nexus_window_a_file_that_may_work_later_is_kept_and_used_by_another_try) {
    FlowRig t;
    t.r.mod(300);
    t.r.net.refuse.insert(300);
    t.want(300);
    const fs::path staging = t.r.m->where().manager_dir / "staging";
    std::error_code ec;
    fs::remove_all(staging, ec);
    th::write_file(staging, "in the way");   // nothing can be unpacked for now
    CHECK(t.deliver(300));
    CHECK(t.ends.back() == NexusFlowEnd::Failed);
    const fs::path file = t.received() / path_from_utf8(t.r.net.file_name(300));
    CHECK(after_failure(t.q->state().items[0].error) == AfterFailure::Keep);
    CHECK(fs::exists(file));
    CHECK(!fs::exists(t.r.m->where().manager_dir / "cache" / "archives") || fs::is_empty(t.r.m->where().manager_dir / "cache" / "archives"));   // no second copy stays
    fs::remove(staging, ec);
    t.win.pages.clear();
    const QueueState s = t.q->retry();
    CHECK(s.items.empty() || s.items[0].state == QueueItemState::Done);
    CHECK(t.win.pages.empty());   // no second download
    CHECK_EQ(t.r.order().size(), size_t(1));
}

TEST(what_a_download_is_good_for_after_a_failure) {
    CHECK(after_failure(ErrorCode::ModIncompatible) == AfterFailure::Useless);   // a save, a program, the remake's mod
    CHECK(after_failure(ErrorCode::ModUnsafe) == AfterFailure::Useless);
    CHECK(player_decides(ErrorCode::ModIncompatible) && !player_decides(ErrorCode::ModUnsafe) && !player_decides(ErrorCode::NotApproved) && !player_decides(ErrorCode::ArchiveUnsafePath) && !player_decides(ErrorCode::ArchiveCorrupt));
    CHECK(after_failure(ErrorCode::ArchiveNotZip) == AfterFailure::Refetch);
    CHECK(after_failure(ErrorCode::GameRunning) == AfterFailure::Keep);
    CHECK(after_failure(ErrorCode::IoError) == AfterFailure::Keep);
    CHECK(after_failure(ErrorCode::NetworkError) == AfterFailure::Keep);
}

#ifdef DESMM_TEST_HAS_UI
namespace {

// The program's controller over the fake Nexus, with a recorder for the window. Signed in with a free account.
struct AppRig {
    const ScopedProcessProbe no_game{[](const std::string&) { return false; }};   // whatever runs on this PC
    Rig p;
    std::unique_ptr<CoreBackend> be;
    Localizer loc = strings();
    FakeWindow::Seen win;
    std::string clipboard;
    std::vector<std::string> browser;
    std::unique_ptr<App> app;

    /// A player who has signed in inside the window before (the first time has its own test).
    AppRig() { signed_in_before(p); }
    CoreBackendOptions options() {
        CoreBackendOptions bo;
        bo.locate = p.env.options().locate;   // the same records as p.m
        bo.http = &p.net;
        bo.nexus_keys = &p.keys;
        bo.downloads = p.downloads();
        bo.nxm_root = "Software\\DesmmTestNoSuchKey";
        bo.open_url = [this](const std::string& u) { browser.push_back(u); };
        return bo;
    }
    void open() {
        app.reset();
        be = std::make_unique<CoreBackend>(options());
        Platform plat;
        plat.get_clipboard = [this] { return clipboard; };
        plat.nexus_window = [this](INexusWindowEvents& e) {
            win.events = &e;
            return std::make_unique<FakeWindow>(win);
        };
        app = std::make_unique<App>(*be, loc, AppSettings{}, plat, true);
        settle();
    }
    void settle() {
        for (int i = 0; i < 40; ++i) app->update(0.5);
    }
    void act(const std::string& a) {
        app->dispatch(a);
        settle();
    }
    bool deliver(int64_t mod, int64_t file_id) {
        if (!win.events) return false;
        const std::string name = p.net.file_name(mod), data = p.net.zip_of_file(file_id);
        fs::path to;
        if (!win.events->on_download_start(cdn_of(name), disposition_of(name), int64_t(data.size()), &to)) return false;
        th::write_file(to, data);
        win.events->on_download_done(to);
        settle();
        return true;
    }
    std::string page(int64_t mod, int64_t file_id) const { return "https://www.nexusmods.com/demonssouls/mods/" + std::to_string(mod) + "?tab=files&file_id=" + std::to_string(file_id); }
};

struct NewerProgram final : UpdateService {
    std::string current_version() const override { return "0.1.0"; }
    ReleaseCheck check() override {
        ReleaseCheck r;
        r.manager_version = "9.0.0";
        return r;
    }
    updates::StageResult prepare(const UpdateProgress&, const std::atomic<bool>*) override { return {}; }
    bool apply() override { return false; }
};

}  // namespace

TEST(nexus_window_app_the_program_does_not_update_itself_under_a_download) {
    NewerProgram newer;
    AppRig a;
    a.p.chain();
    a.p.net.refuse = {101, 102, 103};
    a.open();
    a.app->set_updates(&newer);
    a.act("updcentre");   // asks what is new
    a.act("close");
    a.settle();
    a.act("go|explore");
    a.act("sel|nexus-101");
    a.act("cinst|nexus-101");
    a.act("cinst|nexus-101");
    CHECK(a.app->state().modal.kind == ModalKind::Needs);   // it asks before fetching what the mod needs
    a.act("reqall");
    CHECK(a.win.open);
    a.act("selfupd");
    CHECK(a.app->state().modal.kind != ModalKind::SelfUpdate);
    a.act("selfgo");
    CHECK(a.app->state().modal.kind != ModalKind::SelfUpdating);
    CHECK(a.deliver(103, 1030));
    CHECK(a.deliver(102, 1020));
    CHECK(a.deliver(101, 1010));
    a.act("selfupd");   // the queue is over: now it may
    CHECK(a.app->state().modal.kind == ModalKind::SelfUpdate);
}

TEST(nexus_window_app_the_install_button_of_one_mod) {
    AppRig a;
    a.p.chain();
    a.p.net.refuse = {101, 102, 103};
    a.open();
    a.act("go|explore");
    a.act("sel|nexus-101");
    a.act("cinst|nexus-101");
    a.act("cinst|nexus-101");   // the first click may only fetch the page's details
    CHECK(a.app->state().modal.kind == ModalKind::Needs);
    CHECK(!a.win.open);         // nothing starts before the answer
    a.act("reqall");
    CHECK(a.win.open);
    CHECK_EQ(a.win.pages, std::vector<std::string>({page_of(103)}));   // what it needs first
    CHECK(a.deliver(103, 1030));
    CHECK(a.deliver(102, 1020));
    CHECK(a.deliver(101, 1010));
    CHECK(!a.win.open);
    CHECK_EQ(a.p.order(), std::vector<std::string>({"Mod 101", "Mod 102", "Mod 103"}));
}

TEST(nexus_window_app_a_randomizer_offers_ours_first_and_its_file_is_the_players_to_keep_or_delete) {
    for (const bool keep : {true, false}) {
        AppRig a;
        a.p.mod(300);
        a.p.net.mods[300].name = "Item Randomizer";
        a.p.net.refuse = {300};
        a.p.net.programs = {300};
        a.open();
        a.act("go|explore");
        a.act("sel|nexus-300");
        a.act("cinst|nexus-300");
        CHECK(a.app->state().modal.kind == ModalKind::OwnRandomizer);   // before anything is downloaded
        CHECK(!a.win.open);
        a.act("close");
        a.act("cinst|nexus-300");
        CHECK(a.app->state().modal.kind == ModalKind::OwnRandomizer);
        a.act("ownrndgo");   // "download it anyway"
        if (!a.win.open) a.act("cinst|nexus-300");   // the first click may only fetch the page's details
        CHECK(a.app->state().modal.kind != ModalKind::OwnRandomizer);   // asked once
        CHECK(a.win.open);
        CHECK(a.deliver(300, 3000));
        CHECK(a.app->state().modal.kind == ModalKind::Queue && a.app->state().req.queue.failed);
        CHECK_EQ(a.app->state().req.queue.failed_file, std::string("ask"));
        const fs::path received = a.p.m->where().manager_dir / "nexus-downloads" / path_from_utf8(a.p.net.file_name(300));
        const fs::path kept = a.p.downloads() / path_from_utf8(a.p.net.file_name(300));
        CHECK(fs::exists(received));   // the player has not chosen yet
        if (keep) th::write_file(kept, "the player's own file of that name");
        a.app->dispatch(keep ? "reqkeep" : "reqdel");
        const std::string said = a.app->state().toast;   // (it leaves by itself after some seconds)
        a.settle();
        CHECK(!fs::exists(received));
        CHECK(a.app->state().modal.kind == ModalKind::None);
        if (keep) {
            CHECK_EQ(th::read_file(kept), std::string("the player's own file of that name"));   // never replaced
            const fs::path second = a.p.downloads() / path_from_utf8(path_to_utf8(kept.stem()) + " (2).zip");
            CHECK_EQ(th::read_file(second), a.p.net.zip_of(300));
            CHECK(said.find("(2).zip") != std::string::npos);
        } else CHECK(!fs::exists(kept) && said.find("deleted") != std::string::npos);
        CHECK(a.p.order().empty());
    }
}

TEST(nexus_window_app_takes_an_update_through_the_same_queue) {
    AppRig a;
    a.p.mod(101);
    a.p.net.premium = true;
    NexusInstallRequest rq;
    rq.mod_id = 101;
    rq.mod_name = "Mod 101";
    rq.files = {pick(1010)};
    CHECK_OK(a.p.m->install_nexus(rq));
    a.p.mod(103);
    rq.mod_id = 103;
    rq.mod_name = "Mod 103";
    rq.files = {pick(1030)};
    CHECK_OK(a.p.m->install_nexus(rq));
    CHECK_OK(a.p.m->set_enabled("Mod 101", false));
    const auto before = a.p.order();
    // the account is free now, and both have a newer file
    a.p.net.premium = false;
    a.p.net.refuse = {101, 103};
    a.p.net.newer = {101, 103};
    {   // the file lists seen at install time are old news by now
        std::vector<fs::path> caches;
        std::error_code e;
        for (fs::recursive_directory_iterator it(a.p.env.root.path(), e), end; !e && it != end; it.increment(e))
            if (it->is_directory() && it->path().filename() == "api") caches.push_back(it->path());
        CHECK(!caches.empty());
        for (const fs::path& c : caches) fs::remove_all(c, e);
    }
    a.open();
    a.act("upd|Mod 101");
    CHECK(a.win.open);
    CHECK_EQ(a.win.pages, std::vector<std::string>({a.page(101, 1015)}));
    a.act("upd|Mod 103");   // a second one joins the queue
    CHECK(a.deliver(101, 1015));
    CHECK(a.deliver(103, 1035));
    CHECK(!a.win.open);
    CHECK(a.browser.empty());
    CHECK_EQ(a.p.order(), before);   // the same folders, places and on / off
    CHECK(fs::exists(a.p.env.mods() / "Mod 101" / "param" / "file1015" / "data.param"));
    CHECK(!fs::exists(a.p.env.mods() / "Mod 101" / "param" / "file1010"));
    CHECK(fs::exists(a.p.env.mods() / "Mod 103" / "param" / "file1035" / "data.param"));
}

TEST(nexus_window_app_sign_out_closes_the_window_and_forgets_its_profile) {
    AppRig a;
    a.p.mod(101);
    a.p.net.refuse = {101};
    a.open();
    a.act("go|explore");
    a.act("sel|nexus-101");
    a.act("cinst|nexus-101");
    a.act("cinst|nexus-101");
    CHECK(a.win.open);
    const fs::path profile = a.p.m->where().manager_dir / "nexus-browser";
    th::write_file(profile / "EBWebView" / "Cookies", "session");
    a.act("nxlogout");
    CHECK(!a.win.open);
    CHECK(!fs::exists(profile));
    CHECK(a.p.keys.load()->empty());
    CHECK(fs::exists(a.p.m->where().manager_dir / "requirements" / "queue.json"));   // what was asked for is kept
}

namespace {

// A collection of Mod 101 above Mod 103, as another player would share it.
std::string shared_collection() {
    Rig author;
    author.net.premium = true;
    for (int64_t id : {103, 101}) {
        author.mod(id);
        NexusInstallRequest rq;
        rq.mod_id = id;
        rq.mod_name = "Mod " + std::to_string(id);
        rq.files = {pick(id * 10)};
        CHECK_OK(author.m->install_nexus(rq));
    }
    CHECK_OK(author.m->move("Mod 101", MoveSpec{MoveSpec::Kind::ToIndex, 0}));
    auto c = author.m->export_collection("Mine", "me");
    CHECK_OK(c);
    return collection_to_code(c.value());
}

}  // namespace

TEST(nexus_window_collection_order_is_applied_after_a_restart) {
    const std::string code = shared_collection();
    for (const bool player_changes : {false, true}) {
        Rig p;
        p.mod(101);
        p.mod(103);
        p.mod(200);
        p.net.premium = true;
        NexusInstallRequest mine;   // the player's own mod
        mine.mod_id = 200;
        mine.mod_name = "Mod 200";
        mine.files = {pick(2000)};
        CHECK_OK(p.m->install_nexus(mine));
        p.net.premium = false;
        p.net.refuse = {101};
        auto first = p.m->install_collection(collection_from_code(code).value(), true);
        CHECK_OK(first);
        QueueOptions o;
        o.downloads_dir = p.downloads();
        {
            RequirementQueue q(*p.m, o);
            CHECK_OK(queue_manual_downloads(*p.m, q, first->needs_website, code));
            CHECK(q.run().needs_website);
            q.pause();
        }   // the program is closed here
        if (player_changes) CHECK_OK(p.m->set_enabled("Mod 103", false));
        RequirementQueue q(*p.m, o);
        CHECK(q.state().collection && q.state().collection->text == code);
        (void)q.resume();
        p.arrive(101);
        (void)q.poll();
        const QueueState done = q.poll();
        CHECK(done.finished);
        CHECK(!fs::exists(p.m->where().manager_dir / "requirements" / "queue.json"));
        if (player_changes) {
            CHECK(done.collection_result == CollectionOrder::KeptPlayerChanges);
            CHECK(p.order()[1] == "Mod 103 (off)" || p.order()[0] == "Mod 103 (off)");   // still off
        } else {
            CHECK(done.collection_result == CollectionOrder::Applied);
            const auto order = p.order();
            CHECK(std::find(order.begin(), order.end(), "Mod 101") < std::find(order.begin(), order.end(), "Mod 103"));
        }
    }
}

TEST(nexus_window_collection_order_survives_closing_between_the_last_file_and_the_order) {
    const std::string code = shared_collection();
    Rig p;
    p.mod(101);
    p.mod(103);
    p.net.refuse = {101};
    auto first = p.m->install_collection(collection_from_code(code).value(), true);
    CHECK_OK(first);
    QueueOptions o;
    o.downloads_dir = p.downloads();
    {
        RequirementQueue q(*p.m, o);
        CHECK_OK(queue_manual_downloads(*p.m, q, first->needs_website, code));
        (void)q.run();
    }
    // every item is in, as if the program stopped before the order was put in place
    const fs::path file = p.m->where().manager_dir / "requirements" / "queue.json";
    std::string saved = th::read_file(file);
    for (size_t at; (at = saved.find("\"needs_manual_download\"")) != std::string::npos;) saved.replace(at, 23, "\"done\"");
    th::write_file(file, saved);
    NexusInstallRequest rq;
    rq.mod_id = 101;
    rq.mod_name = "Mod 101";
    rq.files = {pick(1010)};
    p.net.premium = true;
    CHECK_OK(p.m->install_nexus(rq));
    const auto wrong = p.order();
    RequirementQueue q(*p.m, o);
    CHECK(q.state().finished);
    const QueueState done = q.run();
    CHECK(done.collection_result == CollectionOrder::Applied);
    CHECK_EQ(p.order(), std::vector<std::string>({"Mod 101", "Mod 103"}));
    CHECK(wrong != p.order());
    CHECK(!fs::exists(file));
}

namespace {

/// The friend's list (Mod 101 and Mod 103) pasted in the window.
void paste_collection(AppRig& a, const std::string& code) {
    a.open();
    a.clipboard = code;
    a.act("go|coll");
    a.act("ctab|install");
    a.act("cpaste");
    CHECK(a.app->state().coll.review);
    CHECK_EQ(a.app->state().coll.plan.to_install, 2);
}

}  // namespace

// 101 needs 102, 102 needs 103; the collection brings 101 and 103.
TEST(nexus_window_app_a_collection_asks_before_fetching_what_it_does_not_bring) {
    const std::string code = shared_collection();
    AppRig a;
    a.p.chain();
    a.p.net.refuse = {101, 102, 103};
    paste_collection(a, code);
    a.act("cplango");
    CHECK(a.app->state().modal.kind == ModalKind::CollectionNeeds);
    CHECK(!a.win.open);          // nothing starts before the answer
    CHECK(a.p.order().empty());
    const std::string html = requirement_modal_html(a.app->state(), a.loc);
    CHECK(html.find("Mod 102") != std::string::npos);
    CHECK(html.find("collall") != std::string::npos);
    size_t missing = 0;
    for (const ReqItem& i : a.app->state().req.collection.steps) missing += i.main ? 0 : 1;
    CHECK_EQ(missing, size_t(1));   // 103 comes with the collection
    a.act("close");
    CHECK(a.p.order().empty());
    a.act("cplango");
    a.act("collall");
    CHECK(a.win.open);
    CHECK_EQ(a.win.pages, std::vector<std::string>({page_of(103)}));
    CHECK(a.deliver(103, 1030));
    CHECK(a.deliver(102, 1020));
    CHECK(a.deliver(101, 1010));
    CHECK(!a.win.open);
    CHECK_EQ(a.p.order(), std::vector<std::string>({"Mod 101", "Mod 102", "Mod 103"}));
    CHECK(a.app->state().coll.done);   // the page's list says so too
}

TEST(nexus_window_app_a_collection_and_what_it_needs_install_without_a_window_on_premium) {
    const std::string code = shared_collection();
    AppRig a;
    a.p.chain();
    a.p.net.premium = true;
    paste_collection(a, code);
    a.act("cplango");
    CHECK(a.app->state().modal.kind == ModalKind::CollectionNeeds);
    a.act("collall");
    CHECK(a.win.pages.empty());
    CHECK_EQ(a.p.order(), std::vector<std::string>({"Mod 101", "Mod 102", "Mod 103"}));
    CHECK(a.app->state().modal.kind == ModalKind::None);
    CHECK(a.app->state().coll.done);
}

TEST(nexus_window_app_only_the_collection_leaves_the_rest_out) {
    const std::string code = shared_collection();
    for (const bool premium : {false, true}) {
        AppRig a;
        a.p.chain();
        a.p.net.premium = premium;
        if (!premium) a.p.net.refuse = {101, 102, 103};
        paste_collection(a, code);
        a.act("cplango");
        a.act("collonly");
        for (int64_t id : {103, 101, 103})   // whichever page is open
            if (a.win.open) (void)a.deliver(id, id * 10);
        CHECK(!a.win.open);
        for (const std::string& page : a.win.pages) CHECK(page.find("/102?") == std::string::npos);
        CHECK_EQ(a.p.order(), std::vector<std::string>({"Mod 101", "Mod 103"}));
        CHECK(a.app->state().coll.done);
    }
}

TEST(nexus_window_app_a_collection_that_brings_everything_does_not_ask) {
    const std::string code = shared_collection();
    AppRig a;
    a.p.mod(101);
    a.p.mod(103);
    a.p.net.premium = true;
    paste_collection(a, code);
    a.act("cplango");
    CHECK(a.app->state().modal.kind == ModalKind::None);
    CHECK_EQ(a.p.order(), std::vector<std::string>({"Mod 101", "Mod 103"}));
}

TEST(nexus_window_app_only_this_mod_does_not_queue_what_it_needs) {
    AppRig a;
    a.p.chain();
    a.p.net.refuse = {101, 102, 103};
    a.open();
    a.act("go|explore");
    a.act("sel|nexus-101");
    a.act("cinst|nexus-101");
    a.act("cinst|nexus-101");
    CHECK(a.app->state().modal.kind == ModalKind::Needs);
    a.act("reqonly");
    CHECK_EQ(a.win.pages, std::vector<std::string>({page_of(101)}));
    CHECK(a.deliver(101, 1010));
    CHECK(!a.win.open);
    CHECK_EQ(a.p.order(), std::vector<std::string>({"Mod 101"}));
}
#endif
#endif
