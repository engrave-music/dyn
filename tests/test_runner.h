#pragma once

#include <cstdio>
#include <cstring>
#include <source_location>
#include <string_view>
#include <vector>

namespace dyn::test {

struct TestCase {
    std::string_view suite;
    std::string_view name;
    void (*fn)();
};

struct Failure {
    std::string_view expr;
    std::string_view file;
    unsigned line;
};

inline std::vector<TestCase> &registry() {
    static std::vector<TestCase> cases;
    return cases;
}

inline int &current_failures() {
    static int count = 0;
    return count;
}

struct Registrar {
    Registrar(std::string_view suite, std::string_view name, void (*fn)()) { registry().push_back(TestCase{suite, name, fn}); }
};

inline void report_failure(std::string_view expr, std::source_location loc = std::source_location::current()) {
    ++current_failures();
    std::fprintf(stderr, "  FAIL %.*s:%u: %.*s\n", static_cast<int>(std::string_view(loc.file_name()).size()), loc.file_name(), loc.line(),
                 static_cast<int>(expr.size()), expr.data());
}

inline int run_all(int argc, char **argv) {
    std::string_view filter;
    for (int i = 1; i < argc; ++i) {
        constexpr std::string_view prefix = "--filter=";
        std::string_view arg(argv[i]);
        if (arg.starts_with(prefix)) {
            filter = arg.substr(prefix.size());
        }
    }

    int total = 0;
    int failed = 0;
    for (const auto &tc : registry()) {
        if (!filter.empty() && tc.suite.find(filter) == std::string_view::npos && tc.name.find(filter) == std::string_view::npos) {
            continue;
        }
        ++total;
        current_failures() = 0;
        tc.fn();
        if (current_failures() > 0) {
            ++failed;
            std::fprintf(stderr, "[  FAILED  ] %.*s.%.*s (%d check(s) failed)\n", static_cast<int>(tc.suite.size()), tc.suite.data(),
                         static_cast<int>(tc.name.size()), tc.name.data(), current_failures());
        }
    }

    std::printf("[==========] %d test(s) ran, %d failed\n", total, failed);
    return failed == 0 ? 0 : 1;
}

} // namespace dyn::test

#define DYN_TEST_CAT_IMPL(a, b) a##b
#define DYN_TEST_CAT(a, b) DYN_TEST_CAT_IMPL(a, b)

#define DYN_TEST(suite, name)                                                                                                  \
    static void DYN_TEST_CAT(dyn_test_fn_, __LINE__)();                                                                        \
    static ::dyn::test::Registrar DYN_TEST_CAT(dyn_test_reg_, __LINE__)(#suite, #name, &DYN_TEST_CAT(dyn_test_fn_, __LINE__)); \
    static void DYN_TEST_CAT(dyn_test_fn_, __LINE__)()

#define DYN_CHECK(expr)                         \
    do {                                        \
        if (!(expr)) {                          \
            ::dyn::test::report_failure(#expr); \
        }                                       \
    } while (false)

#define DYN_REQUIRE(expr)                       \
    do {                                        \
        if (!(expr)) {                          \
            ::dyn::test::report_failure(#expr); \
            return;                             \
        }                                       \
    } while (false)

#define DYN_CHECK_EQ(lhs, rhs) DYN_CHECK((lhs) == (rhs))
#define DYN_REQUIRE_EQ(lhs, rhs) DYN_REQUIRE((lhs) == (rhs))
#define DYN_CHECK_NE(lhs, rhs) DYN_CHECK((lhs) != (rhs))
#define DYN_CHECK_TRUE(expr) DYN_CHECK(static_cast<bool>(expr))
#define DYN_CHECK_FALSE(expr) DYN_CHECK(!static_cast<bool>(expr))

#define DYN_TEST_MAIN() \
    int main(int argc, char **argv) { return ::dyn::test::run_all(argc, argv); }
