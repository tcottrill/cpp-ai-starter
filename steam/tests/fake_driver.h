// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Tim Cottrill - MIT License (see LICENSE).
// A driver the logic tests control. Include from exactly one source file: it
// defines stm::detail::GetDriver(), as a real driver file does.
#pragma once
#include "steam_driver.h"

#include <cstdint>
#include <string>
#include <vector>

struct FakeDriver : stm::detail::Driver {
    // Results the tests set.
    bool compiled = true;
    bool restartResult = false;
    bool initResult = true;
    std::string initReason;
    bool storeResult = true;
    bool needsPresent = false;
    bool deck = false;
    uint64_t userId = 0;
    bool setAchResult = true;
    bool clearAchResult = true;
    bool getAchResult = true;
    bool achValue = false;
    bool progressResult = true;
    bool setStatResult = true;
    bool getStatResult = true;
    int32_t statInt = 0;
    float statFloat = 0.0f;
    bool cloudEnabled = false;
    bool cloudWriteResult = true;
    bool cloudReadResult = true;
    bool cloudExistsResult = false;
    bool cloudDeleteResult = true;
    std::vector<uint8_t> cloudData;

    // What happened.
    std::vector<std::string> calls;
    void (*sink)(bool) = nullptr;
    std::vector<bool> overlayEventsToFire;

    void Note(const char* what) { calls.emplace_back(what); }
    void Note(const char* what, const char* name) { calls.emplace_back(std::string(what) + ":" + name); }

    bool Compiled() const override { return compiled; }
    bool RestartIfNecessary(uint32_t) override { Note("RestartIfNecessary"); return restartResult; }
    bool Init(std::string* reason) override {
        Note("Init");
        if (!initResult && reason) *reason = initReason;
        return initResult;
    }
    // Steam does not allow these inside its callback dispatch; the fake
    // records it so the tests can prove the module never does it.
    bool inRunCallbacks = false;
    bool calledInsideRunCallbacks = false;

    void Shutdown() override {
        Note("Shutdown");
        if (inRunCallbacks) calledInsideRunCallbacks = true;
    }
    void RunCallbacks() override {
        Note("RunCallbacks");
        if (inRunCallbacks) calledInsideRunCallbacks = true;
        inRunCallbacks = true;
        std::vector<bool> events;
        events.swap(overlayEventsToFire);
        for (bool e : events)
            if (sink) sink(e);
        inRunCallbacks = false;
    }
    void SetOverlaySink(void (*s)(bool)) override { Note("SetOverlaySink"); sink = s; }
    bool OverlayNeedsPresent() override { return needsPresent; }
    uint64_t UserId() override { return userId; }
    bool RunningOnSteamDeck() override { return deck; }
    // One achievement's state (achValue), whatever the name: enough for the tests.
    bool SetAchievement(const char* n) override {
        Note("SetAchievement", n);
        if (setAchResult) achValue = true;
        return setAchResult;
    }
    bool ClearAchievement(const char* n) override {
        Note("ClearAchievement", n);
        if (clearAchResult) achValue = false;
        return clearAchResult;
    }
    bool GetAchievement(const char* n, bool* out) override {
        Note("GetAchievement", n);
        if (getAchResult) *out = achValue;
        return getAchResult;
    }
    bool IndicateProgress(const char* n, uint32_t, uint32_t) override { Note("IndicateProgress", n); return progressResult; }
    bool SetStatInt(const char* n, int32_t) override { Note("SetStatInt", n); return setStatResult; }
    bool SetStatFloat(const char* n, float) override { Note("SetStatFloat", n); return setStatResult; }
    bool GetStatInt(const char* n, int32_t* out) override {
        Note("GetStatInt", n);
        if (getStatResult) *out = statInt;
        return getStatResult;
    }
    bool GetStatFloat(const char* n, float* out) override {
        Note("GetStatFloat", n);
        if (getStatResult) *out = statFloat;
        return getStatResult;
    }
    bool StoreStats() override { Note("StoreStats"); return storeResult; }
    bool CloudEnabled() override { return cloudEnabled; }
    bool CloudWrite(const char* n, const void*, size_t) override { Note("CloudWrite", n); return cloudWriteResult; }
    bool CloudRead(const char* n, std::vector<uint8_t>* out) override {
        Note("CloudRead", n);
        *out = cloudData;               // even on failure, so the caller's clearing is tested
        return cloudReadResult;
    }
    bool CloudExists(const char* n) override { Note("CloudExists", n); return cloudExistsResult; }
    bool CloudDelete(const char* n) override { Note("CloudDelete", n); return cloudDeleteResult; }
};

static FakeDriver* g_fake = new FakeDriver();
static FakeDriver& Fake() { return *g_fake; }
static void ReplaceFake() { delete g_fake; g_fake = new FakeDriver(); }

namespace stm { namespace detail {
Driver* GetDriver() { return g_fake; }
}}

static uint64_t g_fakeNowMs = 0;
static uint64_t FakeNow() { return g_fakeNowMs; }
