// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Tim Cottrill - MIT License (see LICENSE).
//
// Internal: the interface between steam.cpp (all the rules) and a backend.
// Programs include steam.h, not this file. Plain C++ types only; nothing
// from Valve. This interface may change between versions of the module.
//
// steam.cpp checks every argument before it calls the driver: names are
// non-null and non-empty, out pointers are non-null, sizes are in range.
// Apart from Compiled(), RestartIfNecessary() and Init(), a driver is only
// called between a successful Init() and Shutdown().
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace stm { namespace detail {

struct Driver {
    virtual ~Driver() = default;

    virtual bool Compiled() const = 0;                    // false only for the null driver
    virtual bool RestartIfNecessary(uint32_t appId) = 0;  // true: Steam is relaunching the program
    virtual bool Init(std::string* reason) = 0;           // reason is never null
    virtual void Shutdown() = 0;
    virtual void RunCallbacks() = 0;                      // may call the overlay sink
    virtual void SetOverlaySink(void (*sink)(bool active)) = 0;
    virtual bool OverlayNeedsPresent() = 0;
    virtual uint64_t UserId() = 0;
    virtual bool RunningOnSteamDeck() = 0;

    virtual bool SetAchievement(const char* name) = 0;
    virtual bool ClearAchievement(const char* name) = 0;
    virtual bool GetAchievement(const char* name, bool* out) = 0;
    virtual bool IndicateProgress(const char* name, uint32_t cur, uint32_t max) = 0;
    virtual bool SetStatInt(const char* name, int32_t v) = 0;
    virtual bool SetStatFloat(const char* name, float v) = 0;
    virtual bool GetStatInt(const char* name, int32_t* out) = 0;
    virtual bool GetStatFloat(const char* name, float* out) = 0;
    virtual bool StoreStats() = 0;

    virtual bool CloudEnabled() = 0;
    virtual bool CloudWrite(const char* name, const void* data, size_t size) = 0;
    virtual bool CloudRead(const char* name, std::vector<uint8_t>* out) = 0;
    virtual bool CloudExists(const char* name) = 0;
    virtual bool CloudDelete(const char* name) = 0;
};

// Defined by the one driver file a program links.
Driver* GetDriver();

// Tests only: replaces the millisecond clock used for the stats schedule.
// nullptr restores std::chrono::steady_clock.
void SetClockForTest(uint64_t (*nowMs)());

}} // namespace stm::detail
