// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Tim Cottrill - MIT License (see LICENSE).
//
// The no-Steam backend. Link this (not steam_driver_sdk.cpp) for a build
// without the Steamworks SDK: stm::Init returns Unavailable and every other
// call does nothing.
#include "steam_driver.h"

namespace stm { namespace detail {

namespace {

struct NullDriver final : Driver {
    bool Compiled() const override { return false; }
    bool RestartIfNecessary(uint32_t) override { return false; }
    bool Init(std::string*) override { return false; }
    void Shutdown() override {}
    void RunCallbacks() override {}
    void SetOverlaySink(void (*)(bool)) override {}
    bool OverlayNeedsPresent() override { return false; }
    uint64_t UserId() override { return 0; }
    bool RunningOnSteamDeck() override { return false; }
    bool SetAchievement(const char*) override { return false; }
    bool ClearAchievement(const char*) override { return false; }
    bool GetAchievement(const char*, bool*) override { return false; }
    bool IndicateProgress(const char*, uint32_t, uint32_t) override { return false; }
    bool SetStatInt(const char*, int32_t) override { return false; }
    bool SetStatFloat(const char*, float) override { return false; }
    bool GetStatInt(const char*, int32_t*) override { return false; }
    bool GetStatFloat(const char*, float*) override { return false; }
    bool StoreStats() override { return false; }
    bool CloudEnabled() override { return false; }
    bool CloudWrite(const char*, const void*, size_t) override { return false; }
    bool CloudRead(const char*, std::vector<uint8_t>*) override { return false; }
    bool CloudExists(const char*) override { return false; }
    bool CloudDelete(const char*) override { return false; }
};

} // namespace

Driver* GetDriver() {
    static NullDriver driver;
    return &driver;
}

}} // namespace stm::detail
