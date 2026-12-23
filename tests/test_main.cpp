// SPDX-License-Identifier: MIT
#ifdef DESMM_TEST_HAS_UI
#include "ui/platform_ui.hpp"
#endif
#include <cstdio>
#include <cstring>

#include "desmm/no_dialogs.hpp"
#include "testing.hpp"

namespace testing {
std::vector<Case>& registry() {
    static std::vector<Case> r;
    return r;
}
int& failures_in_current() {
    static int n = 0;
    return n;
}
void report_failure(const char* file, int line, const std::string& what) {
    ++failures_in_current();
    std::printf("    FAIL %s:%d  %s\n", file, line, what.c_str());
}
}  // namespace testing

int main(int argc, char** argv) {
    desmm::never_open_dialogs();
#ifdef DESMM_TEST_HAS_UI
    desmm::ui::block_external_opens();   // no test may open a browser or a folder window
#endif
    // [name part] or --shard i/n (every n-th test starting at i, to run the suite in parallel processes)
    const char* filter = argc > 1 ? argv[1] : nullptr;
    int shard = 0, shards = 1;
    if (argc > 2 && std::strcmp(argv[1], "--shard") == 0 && std::sscanf(argv[2], "%d/%d", &shard, &shards) == 2 && shards > 0) filter = nullptr;
    int failed = 0, run = 0, index = 0;
    for (const auto& c : testing::registry()) {
        if (index++ % shards != shard) continue;
        if (filter && !std::strstr(c.name, filter)) continue;
        std::printf("[ RUN  ] %s\n", c.name);
        std::fflush(stdout);
        testing::failures_in_current() = 0;
        try {
            c.fn();
        } catch (const std::exception& e) {
            testing::report_failure(__FILE__, __LINE__, std::string("exception: ") + e.what());
        }
        ++run;
        if (testing::failures_in_current()) {
            ++failed;
            std::printf("[ FAIL ] %s\n", c.name);
        } else {
            std::printf("[  OK  ] %s\n", c.name);
        }
    }
    std::printf("\n%d tests run, %d failed.\n", run, failed);
    return failed ? 1 : 0;
}
