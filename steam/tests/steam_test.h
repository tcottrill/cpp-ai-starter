// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Tim Cottrill - MIT License (see LICENSE).
// Smallest possible test support for the steam module's tests.
#pragma once
#include <cstdio>

static int g_tests = 0, g_fails = 0;

#define CHECK(cond) do { \
    ++g_tests; \
    if (!(cond)) { ++g_fails; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } \
} while (0)

#define CHECK_EQ(a, b) do { \
    ++g_tests; \
    if (!((a) == (b))) { ++g_fails; std::printf("FAIL %s:%d: %s == %s\n", __FILE__, __LINE__, #a, #b); } \
} while (0)

#define TEST_MAIN() int main() { \
    run_all(); \
    std::printf("%d checks, %d failures\n", g_tests, g_fails); \
    return g_fails ? 1 : 0; \
}
