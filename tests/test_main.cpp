#include <cstring>

#include "tests/testing.h"

// Usage: osca_tests [substring]   - runs all tests, or those whose name contains substring.
int main(int argc, char** argv) {
    const char* filter = argc > 1 ? argv[1] : nullptr;
    int run = 0;
    int failed_tests = 0;
    for (const auto& t : testing::registry()) {
        if (filter && !std::strstr(t.name, filter)) {
            continue;
        }
        const int before = testing::failures();
        t.fn();
        ++run;
        const bool ok = testing::failures() == before;
        if (!ok) {
            ++failed_tests;
        }
        std::printf("[%s] %s\n", ok ? " OK " : "FAIL", t.name);
    }
    std::printf("\n%d test(s) run, %d failed\n", run, failed_tests);
    return failed_tests == 0 ? 0 : 1;
}
