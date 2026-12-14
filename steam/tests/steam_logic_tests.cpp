// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Tim Cottrill - MIT License (see LICENSE).
// steam.cpp against a fake driver: every rule the module owns, with no SDK
// and no Steam client.
#include "steam.h"
#include "fake_driver.h"
#include "steam_test.h"

#include <cstdint>
#include <string>
#include <vector>

static int g_infos = 0, g_warns = 0, g_errors = 0;

static void CountLog(stm::LogLevel level, const char*, void*) {
    if (level == stm::LogLevel::Info) ++g_infos;
    else if (level == stm::LogLevel::Warn) ++g_warns;
    else ++g_errors;
}

static void Reset() {
    stm::Shutdown();
    stm::SetOverlayCallback(nullptr, nullptr);
    ReplaceFake();
    g_infos = g_warns = g_errors = 0;
    g_fakeNowMs = 1000;
    stm::detail::SetClockForTest(FakeNow);
    stm::SetLogCallback(CountLog, nullptr);
}

static size_t Count(const std::string& what) {
    size_t n = 0;
    for (const std::string& c : Fake().calls) if (c == what) ++n;
    return n;
}

static size_t IndexOf(const std::string& what) {
    for (size_t i = 0; i < Fake().calls.size(); ++i) if (Fake().calls[i] == what) return i;
    return static_cast<size_t>(-1);
}

// Every public function reports "not available" and the driver is not called.
static void CheckAllUnavailable() {
    const size_t before = Fake().calls.size();
    bool b = true; int32_t i = 7; float f = 7.0f; std::vector<uint8_t> v{1};
    CHECK(!stm::Available());
    CHECK_EQ(stm::UserId(), 0u);
    CHECK(!stm::RunningOnSteamDeck());
    CHECK(!stm::OverlayActive());
    CHECK(!stm::OverlayNeedsPresent());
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
    CHECK_EQ(Fake().calls.size(), before);
}

// ---- lifetime ---------------------------------------------------------------

static void test_init_ok() {
    Reset();
    CHECK(stm::Init({480, true}) == stm::InitResult::Ok);
    CHECK(stm::Available());
    CHECK(Fake().calls.size() >= 2);
    CHECK_EQ(Fake().calls[0], std::string("RestartIfNecessary"));
    CHECK_EQ(Fake().calls[1], std::string("Init"));
    CHECK(Fake().sink != nullptr);
}

static void test_init_relaunching() {
    Reset();
    Fake().restartResult = true;
    std::string reason;
    CHECK(stm::Init({480, true}, &reason) == stm::InitResult::Relaunching);
    CHECK(!reason.empty());
    CHECK(!stm::Available());
    CHECK_EQ(Count("Init"), size_t(0));
}

static void test_init_skips_restart_check() {
    Reset();
    Fake().restartResult = true;    // would relaunch if asked
    CHECK(stm::Init({480, false}) == stm::InitResult::Ok);
    CHECK_EQ(Count("RestartIfNecessary"), size_t(0));
}

static void test_init_fails() {
    Reset();
    Fake().initResult = false;
    Fake().initReason = "no client";
    std::string reason;
    CHECK(stm::Init({480, true}, &reason) == stm::InitResult::Unavailable);
    CHECK_EQ(reason, std::string("no client"));
    CHECK(!stm::Available());
    CHECK_EQ(g_infos, 1);
    CheckAllUnavailable();
    stm::Shutdown();
    CHECK_EQ(Count("Shutdown"), size_t(0));     // never started, so nothing to shut down
}

static void test_init_not_compiled() {
    Reset();
    Fake().compiled = false;
    CHECK(stm::Init({480, true}) == stm::InitResult::Unavailable);
    CHECK_EQ(Fake().calls.size(), size_t(0));
}

static void test_init_twice() {
    Reset();
    CHECK(stm::Init({480, true}) == stm::InitResult::Ok);
    const size_t calls = Fake().calls.size();
    CHECK(stm::Init({480, true}) == stm::InitResult::Ok);
    CHECK_EQ(Fake().calls.size(), calls);
    CHECK_EQ(g_warns, 1);
    CHECK(stm::Available());
}

static void test_shutdown() {
    Reset();
    CHECK(stm::Init({480, true}) == stm::InitResult::Ok);
    stm::Shutdown();
    CHECK_EQ(Count("Shutdown"), size_t(1));
    stm::Shutdown();
    CHECK_EQ(Count("Shutdown"), size_t(1));
    CheckAllUnavailable();
    // and it can start again
    CHECK(stm::Init({480, true}) == stm::InitResult::Ok);
    CHECK_EQ(Count("Init"), size_t(2));
}

static void test_identity() {
    Reset();
    Fake().userId = 76561197960287930ull;
    Fake().deck = true;
    CHECK(stm::Init({480, true}) == stm::InitResult::Ok);
    CHECK_EQ(stm::UserId(), 76561197960287930ull);
    CHECK(stm::RunningOnSteamDeck());
}

// ---- overlay ----------------------------------------------------------------

static int g_overlayCalls = 0;
static bool g_overlayLast = false;
static void* g_overlayUser = nullptr;

static void RecordOverlay(bool active, void* user) {
    ++g_overlayCalls;
    g_overlayLast = active;
    g_overlayUser = user;
}

static void StartOk() {
    Reset();
    g_overlayCalls = 0;
    CHECK(stm::Init({480, true}) == stm::InitResult::Ok);
}

static void test_overlay_events() {
    StartOk();
    int marker = 0;
    stm::SetOverlayCallback(RecordOverlay, &marker);
    Fake().overlayEventsToFire = {true};
    stm::Pump();
    CHECK(stm::OverlayActive());
    CHECK_EQ(g_overlayCalls, 1);
    CHECK(g_overlayLast);
    CHECK(g_overlayUser == &marker);
    Fake().overlayEventsToFire = {false};
    stm::Pump();
    CHECK(!stm::OverlayActive());
    CHECK_EQ(g_overlayCalls, 2);
    CHECK(!g_overlayLast);
    Fake().overlayEventsToFire = {true, true};
    stm::Pump();
    CHECK_EQ(g_overlayCalls, 3);        // the repeat is not reported
    stm::Shutdown();
    CHECK(!stm::OverlayActive());       // a closed connection has no open overlay
}

static void ShutdownFromCallback(bool, void*) { ++g_overlayCalls; stm::Shutdown(); }
static void UnsetFromCallback(bool, void*) { ++g_overlayCalls; stm::SetOverlayCallback(nullptr, nullptr); }

static void test_overlay_callback_reenters() {
    StartOk();
    stm::SetOverlayCallback(ShutdownFromCallback, nullptr);
    CHECK(stm::SetStatInt("S", 1));
    g_fakeNowMs += 60000;               // a store is due in this Pump
    Fake().overlayEventsToFire = {true, false};
    stm::Pump();
    CHECK_EQ(g_overlayCalls, 1);        // nothing is delivered after Shutdown
    CHECK(!stm::Available());
    CHECK_EQ(Count("StoreStats"), size_t(1));   // Shutdown's store, not a second one from Pump
    CHECK_EQ(Count("Shutdown"), size_t(1));
    CHECK(IndexOf("StoreStats") < IndexOf("Shutdown"));

    StartOk();
    stm::SetOverlayCallback(UnsetFromCallback, nullptr);
    Fake().overlayEventsToFire = {true, false};
    stm::Pump();
    CHECK_EQ(g_overlayCalls, 1);
    CHECK(!stm::OverlayActive());       // the state still follows the events
}

static void test_overlay_needs_present() {
    StartOk();
    CHECK(!stm::OverlayNeedsPresent());
    Fake().needsPresent = true;
    CHECK(stm::OverlayNeedsPresent());
}

// ---- achievements and stats -------------------------------------------------

static void test_unlock_stores_next_pump() {
    StartOk();
    CHECK(stm::SetStatInt("S", 1));
    stm::Pump();                        // uses up the undelayed first store
    CHECK_EQ(Count("StoreStats"), size_t(1));
    CHECK(stm::UnlockAchievement("ACH_ONE"));
    CHECK_EQ(Count("SetAchievement:ACH_ONE"), size_t(1));
    CHECK_EQ(Count("StoreStats"), size_t(1));
    stm::Pump();                        // same millisecond: an unlock does not wait
    CHECK_EQ(Count("StoreStats"), size_t(2));
    CHECK_EQ(Fake().calls.back(), std::string("StoreStats"));
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(2));
    CHECK(stm::ClearAchievement("ACH_ONE"));
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(3));
}

static void test_stat_store_is_rate_limited() {
    StartOk();
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(0));   // nothing to send
    CHECK(stm::SetStatInt("S", 1));
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(1));   // the first store is not delayed
    g_fakeNowMs += 1000;
    CHECK(stm::SetStatFloat("F", 2.5f));
    CHECK_EQ(Count("SetStatFloat:F"), size_t(1));
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(1));
    g_fakeNowMs += 58999;
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(1));   // 59.999 s
    g_fakeNowMs += 1;
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(2));   // 60 s
}

static void test_store_failure_retries_per_interval() {
    StartOk();
    Fake().storeResult = false;
    CHECK(stm::UnlockAchievement("ACH_ONE"));
    for (int i = 0; i < 100; ++i) stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(1));
    CHECK_EQ(g_warns, 1);
    g_fakeNowMs += 60000;
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(2));
    Fake().storeResult = true;
    g_fakeNowMs += 60000;
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(3));
    g_fakeNowMs += 60000;
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(3));   // sent, nothing pending
}

static void test_store_now_and_shutdown() {
    StartOk();
    stm::StoreStatsNow();
    CHECK_EQ(Count("StoreStats"), size_t(0));
    CHECK(stm::SetStatInt("S", 1));
    stm::StoreStatsNow();
    CHECK_EQ(Count("StoreStats"), size_t(1));
    stm::StoreStatsNow();
    CHECK_EQ(Count("StoreStats"), size_t(1));
    CHECK(stm::SetStatInt("S", 2));
    stm::Shutdown();
    CHECK_EQ(Count("StoreStats"), size_t(2));
    CHECK(Fake().calls.size() >= 2);
    CHECK_EQ(Fake().calls[Fake().calls.size() - 2], std::string("StoreStats"));
    CHECK_EQ(Fake().calls.back(), std::string("Shutdown"));
    // nothing pending is carried into the next session
    CHECK(stm::Init({480, true}) == stm::InitResult::Ok);
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(2));
}

static void test_failed_driver_call_not_dirty() {
    StartOk();
    Fake().setAchResult = false;
    Fake().clearAchResult = false;
    Fake().setStatResult = false;
    CHECK(!stm::UnlockAchievement("ACH_ONE"));
    Fake().achValue = true;             // unlocked, so the clear reaches the driver
    CHECK(!stm::ClearAchievement("ACH_ONE"));
    CHECK(!stm::SetStatInt("S", 1));
    CHECK(!stm::SetStatFloat("S", 1.0f));
    stm::Pump();
    stm::StoreStatsNow();
    CHECK_EQ(Count("StoreStats"), size_t(0));
}

static void test_name_checks() {
    StartOk();
    const size_t before = Fake().calls.size();
    bool b = false; int32_t i = 0; float f = 0.0f;
    const char* bad[2] = {nullptr, ""};
    for (const char* n : bad) {
        CHECK(!stm::UnlockAchievement(n));
        CHECK(!stm::ClearAchievement(n));
        CHECK(!stm::IsAchievementUnlocked(n, &b));
        CHECK(!stm::IndicateAchievementProgress(n, 1, 2));
        CHECK(!stm::SetStatInt(n, 1));
        CHECK(!stm::SetStatFloat(n, 1.0f));
        CHECK(!stm::GetStatInt(n, &i));
        CHECK(!stm::GetStatFloat(n, &f));
    }
    CHECK(!stm::IsAchievementUnlocked("A", nullptr));
    CHECK(!stm::GetStatInt("S", nullptr));
    CHECK(!stm::GetStatFloat("S", nullptr));
    CHECK_EQ(Fake().calls.size(), before);
}

static void test_reads_pass_through() {
    StartOk();
    Fake().achValue = true;
    Fake().statInt = 42;
    Fake().statFloat = 1.5f;
    bool b = false; int32_t i = 0; float f = 0.0f;
    CHECK(stm::IsAchievementUnlocked("ACH_ONE", &b));
    CHECK(b);
    CHECK(stm::GetStatInt("S", &i));
    CHECK_EQ(i, 42);
    CHECK(stm::GetStatFloat("F", &f));
    CHECK(f == 1.5f);
    CHECK(stm::IndicateAchievementProgress("ACH_ONE", 3, 10));
    CHECK_EQ(Count("IndicateProgress:ACH_ONE"), size_t(1));
    Fake().getAchResult = false;
    Fake().getStatResult = false;
    Fake().progressResult = false;
    CHECK(!stm::IsAchievementUnlocked("ACH_ONE", &b));
    CHECK(!stm::GetStatInt("S", &i));
    CHECK(!stm::GetStatFloat("F", &f));
    CHECK(!stm::IndicateAchievementProgress("ACH_ONE", 3, 10));
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(0));   // reads and toasts are not changes
}

// ---- found by the review ----------------------------------------------------

// A game that calls UnlockAchievement every frame while a condition holds.
static void test_unlock_every_frame_stores_once() {
    StartOk();
    for (int i = 0; i < 100; ++i) {
        CHECK(stm::UnlockAchievement("ACH_ONE"));
        stm::Pump();
    }
    CHECK_EQ(Count("SetAchievement:ACH_ONE"), size_t(1));
    CHECK_EQ(Count("StoreStats"), size_t(1));
    // The same for a clear of something already locked.
    StartOk();
    for (int i = 0; i < 100; ++i) {
        CHECK(stm::ClearAchievement("ACH_ONE"));
        stm::Pump();
    }
    CHECK_EQ(Count("ClearAchievement:ACH_ONE"), size_t(0));
    CHECK_EQ(Count("StoreStats"), size_t(0));
}

// A different achievement every frame while the store keeps failing: still
// one attempt per interval and one warning per attempt.
static void test_new_unlocks_do_not_beat_a_failed_store() {
    StartOk();
    Fake().storeResult = false;
    for (int i = 0; i < 100; ++i) {
        Fake().achValue = false;        // as if it were another achievement
        CHECK(stm::UnlockAchievement("ACH_MANY"));
        stm::Pump();
    }
    CHECK_EQ(Count("StoreStats"), size_t(1));
    CHECK_EQ(g_warns, 1);
    g_fakeNowMs += 60000;
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(2));
    // Once a store succeeds, an unlock is immediate again.
    Fake().storeResult = true;
    g_fakeNowMs += 60000;
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(3));
    Fake().achValue = false;
    CHECK(stm::UnlockAchievement("ACH_MANY"));
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(4));
}

// When the achievement state cannot be read, the unlock still goes through.
static void test_unlock_when_state_unreadable() {
    StartOk();
    Fake().getAchResult = false;
    CHECK(stm::UnlockAchievement("ACH_ONE"));
    CHECK_EQ(Count("SetAchievement:ACH_ONE"), size_t(1));
}

static void ShutdownInitFromCallback(bool, void*) {
    ++g_overlayCalls;
    stm::Shutdown();
    CHECK(stm::Init({480, true}) == stm::InitResult::Ok);
    CHECK(stm::SetStatInt("S", 1));
}
static void PumpFromCallback(bool, void*) { ++g_overlayCalls; stm::Pump(); }

// The user's callback must run after the driver's callback dispatch has
// returned: Steam does not allow a shutdown or a nested dispatch inside it.
static void test_overlay_callback_runs_outside_dispatch() {
    StartOk();
    stm::SetOverlayCallback(ShutdownFromCallback, nullptr);
    Fake().overlayEventsToFire = {true, false, true};
    stm::Pump();
    CHECK_EQ(g_overlayCalls, 1);        // the events after the shutdown are dropped
    CHECK(!stm::Available());
    CHECK(!Fake().calledInsideRunCallbacks);

    StartOk();
    stm::SetOverlayCallback(PumpFromCallback, nullptr);
    Fake().overlayEventsToFire = {true};
    stm::Pump();
    CHECK_EQ(g_overlayCalls, 1);
    CHECK_EQ(Count("RunCallbacks"), size_t(2));
    CHECK(!Fake().calledInsideRunCallbacks);

    // Shutdown and a new Init from the callback: the old Pump stops there.
    // Events and stores of the old session are not applied to the new one.
    StartOk();
    stm::SetOverlayCallback(ShutdownInitFromCallback, nullptr);
    Fake().overlayEventsToFire = {true, false, true};
    stm::Pump();
    CHECK_EQ(g_overlayCalls, 1);
    CHECK(stm::Available());
    CHECK(!stm::OverlayActive());
    CHECK_EQ(Count("StoreStats"), size_t(0));   // the new session's stat waits for its own Pump
    CHECK(!Fake().calledInsideRunCallbacks);
    stm::SetOverlayCallback(nullptr, nullptr);
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(1));
}

static void test_store_now_restarts_the_interval() {
    StartOk();
    CHECK(stm::SetStatInt("S", 1));
    stm::StoreStatsNow();
    g_fakeNowMs += 1000;
    CHECK(stm::SetStatInt("S", 2));
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(1));
    g_fakeNowMs += 59000;
    stm::Pump();
    CHECK_EQ(Count("StoreStats"), size_t(2));
}

static void test_init_reason_details() {
    Reset();
    Fake().initResult = false;          // and the driver gives no reason
    std::string reason;
    CHECK(stm::Init({480, true}, &reason) == stm::InitResult::Unavailable);
    CHECK_EQ(reason, std::string("Steam is not available"));
    Fake().initResult = true;
    reason = "stale";
    CHECK(stm::Init({480, true}, &reason) == stm::InitResult::Ok);
    CHECK(reason.empty());
    reason = "stale";
    CHECK(stm::Init({480, true}, &reason) == stm::InitResult::Ok);   // second Init
    CHECK(reason.empty());
}

static void test_cloud_read_always_clears_out() {
    Reset();                            // unavailable
    std::vector<uint8_t> out{9};
    CHECK(!stm::CloudRead("f", &out));
    CHECK(out.empty());
    StartOk();
    out = {9};
    CHECK(!stm::CloudRead("", &out));
    CHECK(out.empty());
}

static void run_review_tests() {
    test_unlock_every_frame_stores_once();
    test_new_unlocks_do_not_beat_a_failed_store();
    test_unlock_when_state_unreadable();
    test_overlay_callback_runs_outside_dispatch();
    test_store_now_restarts_the_interval();
    test_init_reason_details();
    test_cloud_read_always_clears_out();
}

// ---- cloud ------------------------------------------------------------------

static void test_cloud_pass_through() {
    StartOk();
    CHECK(!stm::CloudEnabled());
    Fake().cloudEnabled = true;
    CHECK(stm::CloudEnabled());
    CHECK(stm::CloudWrite("save.dat", "abc", 3));
    CHECK_EQ(Count("CloudWrite:save.dat"), size_t(1));
    Fake().cloudWriteResult = false;
    CHECK(!stm::CloudWrite("save.dat", "abc", 3));
    Fake().cloudData = {1, 2, 3};
    std::vector<uint8_t> out{9, 9};
    CHECK(stm::CloudRead("save.dat", &out));
    CHECK_EQ(out.size(), size_t(3));
    CHECK(out == Fake().cloudData);
    CHECK(!stm::CloudExists("save.dat"));
    Fake().cloudExistsResult = true;
    CHECK(stm::CloudExists("save.dat"));
    CHECK(stm::CloudDelete("save.dat"));
    Fake().cloudDeleteResult = false;
    CHECK(!stm::CloudDelete("save.dat"));
}

static void test_cloud_bad_arguments() {
    StartOk();
    const size_t before = Fake().calls.size();
    std::vector<uint8_t> out;
    const char byte = 'x';
    CHECK(!stm::CloudWrite(nullptr, &byte, 1));
    CHECK(!stm::CloudWrite("", &byte, 1));
    CHECK(!stm::CloudWrite("f", nullptr, 1));
    CHECK_EQ(g_warns, 0);
    CHECK(!stm::CloudWrite("f", &byte, 0));
    CHECK_EQ(g_warns, 1);
    // Only the size is looked at; the data is never touched.
    CHECK(!stm::CloudWrite("f", &byte, size_t(100) * 1024 * 1024 + 1));
    CHECK_EQ(g_warns, 2);
    CHECK(!stm::CloudRead(nullptr, &out));
    CHECK(!stm::CloudRead("", &out));
    CHECK(!stm::CloudRead("f", nullptr));
    CHECK(!stm::CloudExists(nullptr));
    CHECK(!stm::CloudExists(""));
    CHECK(!stm::CloudDelete(nullptr));
    CHECK(!stm::CloudDelete(""));
    CHECK_EQ(Fake().calls.size(), before);
    // The limit itself is allowed (the fake does not read the data).
    CHECK(stm::CloudWrite("f", &byte, size_t(100) * 1024 * 1024));
}

static void test_cloud_read_failure_clears_out() {
    StartOk();
    Fake().cloudReadResult = false;
    Fake().cloudData = {1, 2, 3};       // the fake fills out even though it fails
    std::vector<uint8_t> out{9};
    CHECK(!stm::CloudRead("save.dat", &out));
    CHECK(out.empty());
}

static void test_cloud_unavailable() {
    Reset();
    Fake().cloudEnabled = true;
    std::vector<uint8_t> out{9};
    CHECK(!stm::CloudEnabled());
    CHECK(!stm::CloudWrite("f", "x", 1));
    CHECK(!stm::CloudRead("f", &out));
    CHECK(!stm::CloudExists("f"));
    CHECK(!stm::CloudDelete("f"));
    CHECK_EQ(Fake().calls.size(), size_t(0));
    CHECK_EQ(g_warns, 0);
}

static void run_all() {
    run_review_tests();
    test_cloud_pass_through();
    test_cloud_bad_arguments();
    test_cloud_read_failure_clears_out();
    test_cloud_unavailable();
    test_overlay_events();
    test_overlay_callback_reenters();
    test_overlay_needs_present();
    test_unlock_stores_next_pump();
    test_stat_store_is_rate_limited();
    test_store_failure_retries_per_interval();
    test_store_now_and_shutdown();
    test_failed_driver_call_not_dirty();
    test_name_checks();
    test_reads_pass_through();
    test_init_ok();
    test_init_relaunching();
    test_init_skips_restart_check();
    test_init_fails();
    test_init_not_compiled();
    test_init_twice();
    test_shutdown();
    test_identity();
    Reset();
}

TEST_MAIN()
