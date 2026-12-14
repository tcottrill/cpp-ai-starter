// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Tim Cottrill - MIT License (see LICENSE).
// steam.cpp with the null driver: the build a program gets without the
// Steamworks SDK. Every call must be safe and report "not available".
#include "steam.h"
#include "steam_test.h"

#include <cstdint>
#include <string>
#include <vector>

static int g_logLines = 0;
static int g_infoLines = 0;

static void CountLog(stm::LogLevel level, const char*, void*) {
    ++g_logLines;
    if (level == stm::LogLevel::Info) ++g_infoLines;
}

static void test_before_init() {
    CHECK(!stm::Available());
    CHECK_EQ(stm::UserId(), 0u);
    CHECK(!stm::RunningOnSteamDeck());
    CHECK(!stm::OverlayActive());
    CHECK(!stm::OverlayNeedsPresent());
    bool b = true; int32_t i = 7; float f = 7.0f; std::vector<uint8_t> v{1};
    CHECK(!stm::UnlockAchievement("A"));
    CHECK(!stm::ClearAchievement("A"));
    CHECK(!stm::IsAchievementUnlocked("A", &b));
    CHECK(!stm::IndicateAchievementProgress("A", 1, 2));
    CHECK(!stm::SetStatInt("S", 1));
    CHECK(!stm::SetStatFloat("S", 1.0f));
    CHECK(!stm::GetStatInt("S", &i));
    CHECK(!stm::GetStatFloat("S", &f));
    CHECK(!stm::CloudEnabled());
    CHECK(!stm::CloudWrite("f", "x", 1));
    CHECK(!stm::CloudRead("f", &v));
    CHECK(!stm::CloudExists("f"));
    CHECK(!stm::CloudDelete("f"));
    stm::Pump();
    stm::StoreStatsNow();
    stm::Shutdown();
}

static void test_init_null_driver() {
    std::string reason;
    CHECK(stm::Init({480, true}, &reason) == stm::InitResult::Unavailable);
    CHECK(!reason.empty());
    CHECK(!stm::Available());
    CHECK_EQ(g_logLines, 1);
    CHECK_EQ(g_infoLines, 1);
}

static void test_init_null_reason_pointer() {
    CHECK(stm::Init({480, true}) == stm::InitResult::Unavailable);
    CHECK(stm::Init({480, false}, nullptr) == stm::InitResult::Unavailable);
}

static void test_after_shutdown() {
    stm::Shutdown();
    stm::Shutdown();
    const int before = g_logLines;
    test_before_init();
    CHECK_EQ(g_logLines, before);   // unavailable calls log nothing
}

static void run_all() {
    stm::SetLogCallback(CountLog, nullptr);
    test_before_init();
    CHECK_EQ(g_logLines, 0);
    test_init_null_driver();
    test_init_null_reason_pointer();
    test_after_shutdown();
    stm::SetLogCallback(nullptr, nullptr);
    stm::Pump();                    // no log callback: still safe
}

TEST_MAIN()
