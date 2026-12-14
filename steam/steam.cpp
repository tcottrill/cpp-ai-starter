// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Tim Cottrill - MIT License (see LICENSE).
//
// All of the module's rules: state, argument checks, the stats schedule,
// logging. Nothing from Valve; the backend is behind stm::detail::Driver.
#include "steam.h"
#include "steam_driver.h"

#include <chrono>
#include <cstdarg>
#include <cstdio>

namespace stm {

namespace {

struct State {
    LogFn logFn = nullptr;
    void* logUser = nullptr;
    bool available = false;
    OverlayFn overlayFn = nullptr;
    void* overlayUser = nullptr;
    bool overlayActive = false;
    // Stats schedule: see Pump().
    bool dirty = false;             // changes not yet sent
    bool urgent = false;            // an achievement changed: send on the next Pump
    bool everAttempted = false;     // false until the first store of this session
    bool lastFailed = false;        // the last store failed: wait a full interval
    uint64_t lastAttemptMs = 0;
    // Overlay events reported by the driver during RunCallbacks(), delivered
    // by Pump() after it returns.
    std::vector<bool> overlayQueue;
    // Changes at every successful Init and at Shutdown, so a Pump that was
    // interrupted by its own callback can tell.
    uint32_t session = 0;
    uint64_t (*clock)() = nullptr;
};

State g;

// Stats are sent at most this often, except after an achievement change.
const uint64_t kStoreIntervalMs = 60000;

// Steam's limit for one cloud file write.
const size_t kCloudMaxWriteBytes = size_t(100) * 1024 * 1024;

uint64_t NowMs() {
    if (g.clock) return g.clock();
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
}

bool BadName(const char* name) { return !name || !name[0]; }

void Logf(LogLevel level, const char* fmt, ...) {
    if (!g.logFn) return;
    char buf[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    g.logFn(level, buf, g.logUser);
}

detail::Driver* Drv() { return detail::GetDriver(); }

// One store attempt. A failure keeps the changes pending; the next attempt
// is a full interval later, never the next frame.
void TryStore() {
    g.lastAttemptMs = NowMs();
    g.everAttempted = true;
    g.urgent = false;
    g.lastFailed = !Drv()->StoreStats();
    if (!g.lastFailed)
        g.dirty = false;
    else
        Logf(LogLevel::Warn, "steam: storing stats failed; will retry in %u s",
             static_cast<unsigned>(kStoreIntervalMs / 1000));
}

// Called by the driver from RunCallbacks(). Only queues: the program's
// callback must not run inside Steam's callback dispatch, where a shutdown
// or a nested dispatch is not allowed.
void OverlaySink(bool active) {
    if (g.available) g.overlayQueue.push_back(active);
}

void ResetSession() {
    g.overlayActive = false;
    g.overlayQueue.clear();
    g.dirty = g.urgent = g.everAttempted = g.lastFailed = false;
    ++g.session;
}

} // namespace

namespace detail {
void SetClockForTest(uint64_t (*nowMs)()) { g.clock = nowMs; }
}

// ---- lifetime ---------------------------------------------------------------

void SetLogCallback(LogFn fn, void* user) {
    g.logFn = fn;
    g.logUser = user;
}

InitResult Init(const InitInfo& info, std::string* reason) {
    if (g.available) {
        Logf(LogLevel::Warn, "steam: Init called while already running; ignored");
        if (reason) reason->clear();
        return InitResult::Ok;
    }
    std::string why;
    InitResult result = InitResult::Unavailable;
    detail::Driver* drv = Drv();
    if (!drv->Compiled()) {
        why = "built without Steam support";
    } else if (info.relaunchThroughSteam && drv->RestartIfNecessary(info.appId)) {
        why = "not started through Steam; Steam is relaunching the program";
        result = InitResult::Relaunching;
    } else if (!drv->Init(&why)) {
        if (why.empty()) why = "Steam is not available";
    } else {
        why.clear();
        g.available = true;
        ResetSession();
        drv->SetOverlaySink(&OverlaySink);
        result = InitResult::Ok;
    }
    if (result == InitResult::Ok)
        Logf(LogLevel::Info, "steam: ready (app %u)", static_cast<unsigned>(info.appId));
    else
        Logf(LogLevel::Info, "steam: %s", why.c_str());
    if (reason) *reason = why;
    return result;
}

void Pump() {
    if (!g.available) return;
    const uint32_t session = g.session;
    Drv()->RunCallbacks();

    // Deliver the overlay events now that the driver's dispatch has returned.
    // The callback may shut the module down, start it again, or call Pump;
    // any of those ends this Pump.
    std::vector<bool> events;
    events.swap(g.overlayQueue);
    for (bool active : events) {
        if (g.session != session) return;
        if (active == g.overlayActive) continue;
        g.overlayActive = active;
        const OverlayFn fn = g.overlayFn;
        void* const user = g.overlayUser;
        if (fn) fn(active, user);
    }
    if (g.session != session) return;

    if (!g.dirty) return;
    // An achievement change goes out at once, unless the last store failed:
    // then everything waits a full interval, so a failing store is tried
    // once per interval and never once per frame.
    // Unsigned subtraction: a clock that stepped backwards reads as "long ago".
    const bool due = NowMs() - g.lastAttemptMs >= kStoreIntervalMs;
    if (!g.everAttempted || due || (g.urgent && !g.lastFailed))
        TryStore();
}

void Shutdown() {
    if (!g.available) return;
    if (g.dirty && !Drv()->StoreStats())
        Logf(LogLevel::Warn, "steam: pending stats were not sent before shutdown");
    Drv()->Shutdown();
    g.available = false;
    ResetSession();
}

bool Available() { return g.available; }

uint64_t UserId() { return g.available ? Drv()->UserId() : 0; }

bool RunningOnSteamDeck() { return g.available && Drv()->RunningOnSteamDeck(); }

// ---- overlay ----------------------------------------------------------------

bool OverlayActive() { return g.available && g.overlayActive; }

void SetOverlayCallback(OverlayFn fn, void* user) {
    g.overlayFn = fn;
    g.overlayUser = user;
}

bool OverlayNeedsPresent() { return g.available && Drv()->OverlayNeedsPresent(); }

// ---- achievements and stats -------------------------------------------------

bool UnlockAchievement(const char* apiName) {
    if (!g.available || BadName(apiName)) return false;
    // Already unlocked: nothing to send. Steam reports success for a repeat
    // unlock, so without this a game that unlocks every frame while a
    // condition holds would store every frame.
    bool unlocked = false;
    if (Drv()->GetAchievement(apiName, &unlocked) && unlocked) return true;
    if (!Drv()->SetAchievement(apiName)) return false;
    g.dirty = g.urgent = true;
    return true;
}

bool ClearAchievement(const char* apiName) {
    if (!g.available || BadName(apiName)) return false;
    bool unlocked = true;
    if (Drv()->GetAchievement(apiName, &unlocked) && !unlocked) return true;
    if (!Drv()->ClearAchievement(apiName)) return false;
    g.dirty = g.urgent = true;
    return true;
}

bool IsAchievementUnlocked(const char* apiName, bool* out) {
    if (!g.available || BadName(apiName) || !out) return false;
    return Drv()->GetAchievement(apiName, out);
}

bool IndicateAchievementProgress(const char* apiName, uint32_t current, uint32_t max) {
    if (!g.available || BadName(apiName)) return false;
    return Drv()->IndicateProgress(apiName, current, max);
}

bool SetStatInt(const char* name, int32_t value) {
    if (!g.available || BadName(name)) return false;
    if (!Drv()->SetStatInt(name, value)) return false;
    g.dirty = true;
    return true;
}

bool SetStatFloat(const char* name, float value) {
    if (!g.available || BadName(name)) return false;
    if (!Drv()->SetStatFloat(name, value)) return false;
    g.dirty = true;
    return true;
}

bool GetStatInt(const char* name, int32_t* out) {
    if (!g.available || BadName(name) || !out) return false;
    return Drv()->GetStatInt(name, out);
}

bool GetStatFloat(const char* name, float* out) {
    if (!g.available || BadName(name) || !out) return false;
    return Drv()->GetStatFloat(name, out);
}

void StoreStatsNow() {
    if (g.available && g.dirty) TryStore();
}

// ---- cloud ------------------------------------------------------------------

bool CloudEnabled() { return g.available && Drv()->CloudEnabled(); }

bool CloudWrite(const char* name, const void* data, size_t size) {
    if (!g.available || BadName(name) || !data) return false;
    if (size == 0) {
        Logf(LogLevel::Warn, "steam: CloudWrite(%s) refused: empty file", name);
        return false;
    }
    if (size > kCloudMaxWriteBytes) {
        Logf(LogLevel::Warn, "steam: CloudWrite(%s) refused: larger than 100 MiB", name);
        return false;
    }
    return Drv()->CloudWrite(name, data, size);
}

bool CloudRead(const char* name, std::vector<uint8_t>* out) {
    if (!out) return false;
    out->clear();
    if (!g.available || BadName(name)) return false;
    if (Drv()->CloudRead(name, out)) return true;
    out->clear();
    return false;
}

bool CloudExists(const char* name) {
    if (!g.available || BadName(name)) return false;
    return Drv()->CloudExists(name);
}

bool CloudDelete(const char* name) {
    if (!g.available || BadName(name)) return false;
    return Drv()->CloudDelete(name);
}

} // namespace stm
