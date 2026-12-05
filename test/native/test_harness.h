#ifndef BLINDSTORM_TEST_HARNESS_H
#define BLINDSTORM_TEST_HARNESS_H

#include <stdio.h>

namespace bs::test {

struct SuiteContext {
    const char* current_name = "";
    int failures = 0;
    int current_failed = 0;
};

using TestFn = void (*)(SuiteContext&);

inline void runTestCase(SuiteContext& ctx, const char* name, TestFn fn) noexcept {
    ctx.current_name = name;
    ctx.current_failed = 0;
    fn(ctx);
    if (ctx.current_failed == 0) {
        printf("[PASS] %s\n", name);
    }
}

} // namespace bs::test

#define BS_TEST_CHECK(ctx, expr)                                                            \
    do {                                                                                    \
        if (!(expr)) {                                                                      \
            printf("[FAIL] %s: %s:%d (%s)\n", (ctx).current_name, __FILE__, __LINE__, #expr); \
            ++(ctx).failures;                                                               \
            ++(ctx).current_failed;                                                         \
            return;                                                                         \
        }                                                                                   \
    } while (0)

#endif // BLINDSTORM_TEST_HARNESS_H
