#pragma once

#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace aster::test {

inline int g_failures = 0;
inline int g_checks = 0;

inline void check(bool condition, std::string_view expr,
                  std::string_view file, int line) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::fprintf(stderr, "  FAIL %.*s:%d: %.*s\n",
                     static_cast<int>(file.size()), file.data(), line,
                     static_cast<int>(expr.size()), expr.data());
    }
}

inline void run_case(std::string_view name, void (*fn)()) {
    const int before = g_failures;
    std::printf("[ RUN ] %.*s\n", static_cast<int>(name.size()), name.data());
    fn();
    if (g_failures == before) {
        std::printf("[  OK ] %.*s\n", static_cast<int>(name.size()), name.data());
    }
}

inline int summary() {
    std::printf("\n=== %d checks, %d failures ===\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

} // namespace aster::test

#define ASTER_CHECK(expr) \
    ::aster::test::check(static_cast<bool>(expr), #expr, __FILE__, __LINE__)

#define ASTER_CASE(name, fn) ::aster::test::run_case(name, fn)
