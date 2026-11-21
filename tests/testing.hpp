// SPDX-License-Identifier: MIT
// A tiny test harness (no external dependency): TEST(name) { CHECK(...); }
#pragma once

#include <cstdio>
#include <functional>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

namespace testing {

struct Case {
    const char* name;
    std::function<void()> fn;
};
std::vector<Case>& registry();
int& failures_in_current();
void report_failure(const char* file, int line, const std::string& what);

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) { registry().push_back({name, std::move(fn)}); }
};

template <class T>
std::string show(const T& v);
template <class T>
std::string show_value(const T& v) {
    if constexpr (std::is_enum_v<T>) {
        return std::to_string(int(v));
    } else {
        std::ostringstream o;
        o << v;
        return o.str();
    }
}
template <class T>
std::string show_value(const std::vector<T>& v) {
    std::string s = "[";
    for (size_t i = 0; i < v.size(); ++i) s += (i ? ", " : "") + show(v[i]);
    return s + "]";
}
template <class T>
std::string show(const T& v) {
    return show_value(v);
}
inline std::string show(bool v) { return v ? "true" : "false"; }
inline std::string show(const std::string& v) { return "\"" + v + "\""; }
inline std::string show(const char* v) { return std::string("\"") + v + "\""; }

}  // namespace testing

#define TEST(name)                                                       \
    static void test_##name();                                           \
    static testing::Registrar registrar_##name(#name, test_##name);      \
    static void test_##name()

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) testing::report_failure(__FILE__, __LINE__, "CHECK(" #cond ")");     \
    } while (0)

#define CHECK_EQ(a, b)                                                                                          \
    do {                                                                                                        \
        const auto va_ = (a);                                                                                  \
        const auto vb_ = (b);                                                                                  \
        if (!(va_ == vb_))                                                                                      \
            testing::report_failure(__FILE__, __LINE__, std::string("CHECK_EQ(" #a ", " #b ")  left=") +       \
                                                           testing::show(va_) + "  right=" + testing::show(vb_)); \
    } while (0)

// For desmm::Result / Status: shows the diagnostic when it is an error.
#define CHECK_OK(r)                                                                                                    \
    do {                                                                                                               \
        const auto& r_ = (r);                                                                                          \
        if (!r_.ok()) testing::report_failure(__FILE__, __LINE__, std::string("CHECK_OK(" #r ") failed: ") + r_.error().message); \
    } while (0)

#define CHECK_ERR(r, expected_code)                                                                                    \
    do {                                                                                                               \
        const auto& r_ = (r);                                                                                          \
        if (r_.ok()) testing::report_failure(__FILE__, __LINE__, "CHECK_ERR(" #r "): it succeeded");                   \
        else if (r_.error().code != (expected_code))                                                                   \
            testing::report_failure(__FILE__, __LINE__, std::string("CHECK_ERR(" #r "): got ") + desmm::code_name(r_.error().code) + ": " + r_.error().message); \
    } while (0)
