// SPDX-License-Identifier: MIT
// Copyright (C) 2026 Tim Cottrill - MIT License (see LICENSE).
//
// steam: a thin Steam layer behind a header with nothing from Valve in it.
//
// A program compiles steam.cpp and exactly ONE driver file:
//   steam_driver_null.cpp   no Steam; every call safely does nothing
//   steam_driver_sdk.cpp    the Steamworks SDK (phase 2, not written yet)
//
// Usage:
//
//   stm::SetLogCallback(MyLog, nullptr);
//   std::string why;
//   switch (stm::Init({MY_APP_ID}, &why)) {      // BEFORE creating the renderer device
//   case stm::InitResult::Relaunching: return 0; // Steam is starting the program again
//   case stm::InitResult::Unavailable: break;    // carry on without Steam
//   case stm::InitResult::Ok:          break;
//   }
//   stm::SetOverlayCallback(OnOverlay, game);    // pause, release input
//   while (running) {
//       stm::Pump();                             // once per frame
//       ...
//       if (won) stm::UnlockAchievement("ACH_WIN");
//   }
//   stm::Shutdown();
//
// Init clears *reason when the result is Ok.
// Every function is safe before Init, after a failed Init and after Shutdown;
// it then returns false, 0 or InitResult::Unavailable and logs nothing.
// One owner thread. One Steam connection per process.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace stm {

enum class LogLevel { Info, Warn, Error };
using LogFn = void (*)(LogLevel level, const char* message, void* user);

// Called from Pump() when the overlay opens (true) or closes (false).
using OverlayFn = void (*)(bool active, void* user);

enum class InitResult {
    Ok,           // Steam is available
    Unavailable,  // no client, app not owned, or built with the null driver: run without Steam
    Relaunching,  // Steam is starting the program again: exit now
};

struct InitInfo {
    uint32_t appId = 0;
    // Ask Steam to relaunch the program when it was not started through
    // Steam (a double-click on the executable). With it off, such a start
    // is not relaunched: Init goes on and returns Unavailable when Steam
    // cannot tell which app this is. A development run with
    // steam_appid.txt beside the executable is never relaunched either way.
    bool relaunchThroughSteam = true;
};

// ---- lifetime ---------------------------------------------------------------

void SetLogCallback(LogFn fn, void* user);

// reason, when given, receives one line saying why the result is not Ok.
// A second Init while available returns Ok and changes nothing.
InitResult Init(const InitInfo& info, std::string* reason = nullptr);

// Once per frame: runs Steam's callbacks, then sends pending stats (see SetStatInt).
void Pump();

// Sends pending stats, then closes the connection. Safe to call twice.
void Shutdown();

bool Available();
uint64_t UserId();              // 64-bit Steam id, 0 when unavailable
bool RunningOnSteamDeck();

// ---- overlay ----------------------------------------------------------------

bool OverlayActive();
// May be set before Init. The callback runs inside Pump(), after Steam's own
// callbacks have returned, and may call any function here, Shutdown included.
void SetOverlayCallback(OverlayFn fn, void* user);
// For a program that does not draw every frame: true while the overlay needs
// a frame presented.
bool OverlayNeedsPresent();

// ---- achievements and stats -------------------------------------------------
//
// Names are the API names from the partner site. Null or empty names return
// false. Changes are sent to Steam by Pump(): an achievement on the next
// Pump, stats at most once every 60 seconds, everything at Shutdown.
// Unlocking an achievement that is already unlocked returns true and sends
// nothing, so calling UnlockAchievement every frame while a condition holds
// is safe.

bool UnlockAchievement(const char* apiName);
bool ClearAchievement(const char* apiName);            // development only
bool IsAchievementUnlocked(const char* apiName, bool* out);
// Shows Steam's progress toast ("12 / 50"). Does not unlock anything.
bool IndicateAchievementProgress(const char* apiName, uint32_t current, uint32_t max);
// A stat is an int or a float, as defined on the partner site; use the
// matching pair. (Separate names, not overloads: SetStat(name, someSizeT)
// would not compile.)
bool SetStatInt(const char* name, int32_t value);
bool SetStatFloat(const char* name, float value);
bool GetStatInt(const char* name, int32_t* out);
bool GetStatFloat(const char* name, float* out);
// Sends pending changes now instead of waiting for Pump's schedule, for
// example at the end of a level. Not rate-limited: never call it every frame.
void StoreStatsNow();

// ---- cloud ------------------------------------------------------------------
//
// Steam Auto-Cloud (a save folder named on the partner site) needs none of
// these and is the first choice. These are for a program that wants to
// control each file. Writes are whole files, 1 byte to 100 MiB.

bool CloudEnabled();            // enabled for the account AND for the app
bool CloudWrite(const char* name, const void* data, size_t size);
bool CloudRead(const char* name, std::vector<uint8_t>* out);   // out is empty on failure
bool CloudExists(const char* name);
bool CloudDelete(const char* name);

} // namespace stm
