// SPDX-License-Identifier: MIT
// The lock between processes (the UI and the command line): exclusivity, release, and what a second manager sees.
#include <chrono>
#include <thread>

#include "desmm/process_lock.hpp"
#include "helpers.hpp"

using namespace desmm;
using th::Env;
using th::put;

TEST(process_lock_is_exclusive_and_released) {
    th::TempDir dir;
    const fs::path f = dir / "manager/manager.lock";
    ProcessLock a, b;
    CHECK(a.acquire(f, 0));
    CHECK(a.held());
    CHECK(!b.acquire(f, 0));        // a second holder is refused, it does not hang
    a.release();
    CHECK(!a.held());
    CHECK(b.acquire(f, 0));         // and gets it once the first lets go
}

TEST(process_lock_waits_for_the_holder) {
    th::TempDir dir;
    const fs::path f = dir / "m/manager.lock";
    ProcessLock a;
    CHECK(a.acquire(f, 0));
    std::thread t([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        a.release();
    });
    ProcessLock b;
    CHECK(b.acquire(f, 3000));      // waits, then succeeds
    t.join();
}

TEST(a_change_is_refused_with_a_plain_message_when_another_process_holds_the_lock) {
    Env env;
    put(env.mods(), "A/menu/a.tpf");
    auto opt = env.options();
    opt.lock_wait_ms = 100;
    auto m = Manager::open(opt);
    CHECK_OK(m);
    ProcessLock other;                                    // stands for the UI or the CLI in another process
    CHECK(other.acquire(env.manager() / "manager.lock", 0));
    auto st = m.value()->set_enabled("A", true);
    CHECK(!st.ok());
    CHECK(st.error().message.find("Another copy") != std::string::npos);
    other.release();
    CHECK_OK(m.value()->set_enabled("A", true));          // and works when it is free
}

TEST(a_second_manager_sees_the_notes_the_first_one_saved) {
    Env env;
    put(env.mods(), "A/menu/a.tpf");
    auto m1 = Manager::open(env.options());
    auto m2 = Manager::open(env.options());
    CHECK_OK(m1);
    CHECK_OK(m2);
    MetaPatch p;
    p.note = "from one";
    CHECK_OK(m1.value()->set_meta("A", p));
    MetaPatch q;
    q.color = "#5e7d3b";
    CHECK_OK(m2.value()->set_meta("A", q));               // must not wipe the note the other one wrote
    auto st = m1.value()->state();
    CHECK_OK(st);
    CHECK_EQ(st->mods["A"].note, std::string("from one"));
    CHECK_EQ(st->mods["A"].color, std::string("#5e7d3b"));
}
