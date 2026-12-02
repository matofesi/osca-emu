// Minimal self-registering unit test framework (no external dependencies).
#pragma once

#include <cstdio>
#include <functional>
#include <string>
#include <vector>

namespace testing {

struct TestCase {
    const char* name;
    std::function<void()> fn;
};

inline std::vector<TestCase>& registry() {
    static std::vector<TestCase> tests;
    return tests;
}

inline int& failures() {
    static int count = 0;
    return count;
}

struct Registrar {
    Registrar(const char* name, std::function<void()> fn) {
        registry().push_back({name, std::move(fn)});
    }
};

}  // namespace testing

#define TEST_CONCAT_(a, b) a##b
#define TEST_CONCAT(a, b) TEST_CONCAT_(a, b)

#define TEST(name)                                                              \
    static void TEST_CONCAT(test_fn_, name)();                                  \
    static ::testing::Registrar TEST_CONCAT(test_reg_, name)(#name,             \
                                                    TEST_CONCAT(test_fn_, name)); \
    static void TEST_CONCAT(test_fn_, name)()

#define CHECK(cond)                                                             \
    do {                                                                        \
        if (!(cond)) {                                                          \
            std::fprintf(stderr, "  %s:%d: CHECK failed: %s\n", __FILE__,       \
                         __LINE__, #cond);                                      \
            ++::testing::failures();                                            \
        }                                                                       \
    } while (0)

#define CHECK_EQ(a, b)                                                          \
    do {                                                                        \
        const auto va_ = (a);                                                   \
        const auto vb_ = (b);                                                   \
        if (!(va_ == vb_)) {                                                    \
            std::fprintf(stderr, "  %s:%d: CHECK_EQ failed: %s == %s "          \
                         "(0x%llx vs 0x%llx)\n", __FILE__, __LINE__, #a, #b,    \
                         (unsigned long long)va_, (unsigned long long)vb_);     \
            ++::testing::failures();                                            \
        }                                                                       \
    } while (0)
