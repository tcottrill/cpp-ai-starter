// SPDX-License-Identifier: MIT
// microtest.h: the CHECK macro and float comparisons used by sprite_anim's tests.
#pragma once

#include <cmath>
#include <cstdio>

#include "MathUtils.h"

namespace microtest {
inline int& failed() { static int n = 0; return n; }
inline int& passed() { static int n = 0; return n; }
} // namespace microtest

#define CHECK(cond)                                                                    \
    do {                                                                               \
        if (cond) ++microtest::passed();                                               \
        else {                                                                         \
            ++microtest::failed();                                                     \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                \
        }                                                                              \
    } while (0)

inline bool near(float a, float b, float eps = 1e-4f) { return std::fabs(a - b) <= eps; }
inline bool near(const aae::math::vec2& a, const aae::math::vec2& b, float eps = 1e-4f)
{
    return near(a.x, b.x, eps) && near(a.y, b.y, eps);
}

// Prints "N passed, M failed"; returns the process exit code (1 on any failure).
inline int microtest_summary()
{
    std::printf("%d passed, %d failed\n", microtest::passed(), microtest::failed());
    return microtest::failed() ? 1 : 0;
}
