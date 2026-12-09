// Minimal assert-style test harness: CHECK records failures and keeps going; main returns Checks::Exit().
#pragma once
#include <cstdio>

namespace Checks {
inline int failures = 0, passed = 0;
inline int Exit() {
    std::printf("%d passed, %d failed\n", passed, failures);
    return failures ? 1 : 0;
}
}  // namespace Checks

#define CHECK(cond)                                                                   \
    do {                                                                              \
        if (cond) ++Checks::passed;                                                   \
        else { ++Checks::failures; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
    } while (0)
