# steam: a thin Steam layer behind a Valve-free header

For a program that ships on Steam, on Windows and Linux: start-up and the relaunch-through-Steam check, the per-frame pump, overlay state, achievements and stats, cloud files. One header, `steam.h`, namespace `stm`, with nothing from Valve in it. A program that includes it builds and runs whether or not the Steamworks SDK is present and whether or not Steam is running. C++17, standard library only, no other module needed. MIT.

It is a start, not a wrapper for the whole SDK. Steam Input, the on-screen keyboard, rich presence, leaderboards, DLC, Workshop and networking are not here.

## State

**The real backend is not written yet.** It needs the Steamworks SDK, which was not available when this was built (2026-12-14). Today the module has the whole public API, all of its rules, and the no-Steam driver. A program can already be written against `steam.h` and ship a build that runs without Steam; `stm::Init` returns `Unavailable` and every call does nothing.

What exists is tested without Valve: about 600 checks on Windows (MSVC, C++17 and C++20) and Linux (g++). Nothing here has talked to a Steam client. `DESIGN.md` describes the second phase.

## Files

| File | Job |
|---|---|
| `steam.h` | the public API |
| `steam.cpp` | every rule the module owns: state, argument checks, the stats schedule, logging |
| `steam_driver.h` | internal interface between `steam.cpp` and a backend; may change |
| `steam_driver_null.cpp` | the no-Steam backend |
| `steam_driver_sdk.cpp` | the Steamworks SDK backend. **Not written yet** |
| `CMakeLists.txt` | target `shared_steam` for Linux |
| `packaging\` | SteamPipe upload templates and their README |
| `tests\` | the tests and their scripts |
| `DESIGN.md` | the design, including what phase 2 adds |

## Entry points

All in `steam.h`; the comments there are the reference.

- Lifetime: `SetLogCallback`, `Init(InitInfo, &reason)` returning `Ok`, `Unavailable` or `Relaunching`, `Pump()`, `Shutdown()`, `Available()`, `UserId()`, `RunningOnSteamDeck()`.
- Overlay: `OverlayActive()`, `SetOverlayCallback(fn, user)`, `OverlayNeedsPresent()`.
- Achievements and stats: `UnlockAchievement`, `ClearAchievement`, `IsAchievementUnlocked`, `IndicateAchievementProgress`, `SetStatInt` / `GetStatInt`, `SetStatFloat` / `GetStatFloat`, `StoreStatsNow()`.
- Cloud: `CloudEnabled()`, `CloudWrite`, `CloudRead`, `CloudExists`, `CloudDelete`.

```cpp
#include "steam.h"

static void SteamLog(stm::LogLevel level, const char* msg, void*) {
    if (level == stm::LogLevel::Info) LOG_INFO("%s", msg); else LOG_WARN("%s", msg);
}
static void OnOverlay(bool active, void* user) {
    static_cast<Game*>(user)->SetPaused(active);    // and release held keys
}

int AppMain(int argc, char** argv) {
    stm::SetLogCallback(SteamLog, nullptr);
    std::string why;
    switch (stm::Init({MY_APP_ID}, &why)) {         // before the renderer device exists
    case stm::InitResult::Relaunching: return 0;    // Steam is starting the program again
    case stm::InitResult::Unavailable: break;       // carry on without Steam
    case stm::InitResult::Ok:          break;
    }
    stm::SetOverlayCallback(OnOverlay, &game);

    while (window.PumpEvents()) {
        stm::Pump();                                // once per frame
        RunFrame();
        if (game.JustWon()) stm::UnlockAchievement("ACH_WIN_ONE_GAME");
    }
    stm::Shutdown();                                // sends pending stats
    return window.ExitCode();
}
```

## How to integrate

1. Copy the folder (keep it byte-identical to this master). Put it on the include path.
2. Compile `steam.cpp` and exactly one driver file. Today that is `steam_driver_null.cpp`. On Linux, `add_subdirectory(steam)` and link `shared_steam` does the same.
3. Pass a log callback that forwards to the program's logger.
4. Call `Init` before creating the renderer device, `Pump` once per frame, `Shutdown` at exit.

Reserved for the real backend: the environment variable `STEAMWORKS_SDK` (the `.bat` scripts) and the CMake variable `STEAMWORKS_SDK_DIR`, each naming the SDK's `sdk` folder. Setting `STEAMWORKS_SDK_DIR` today stops CMake with an error, so nobody gets a no-Steam build after asking for Steam.

## Tests

```
tests\build_and_run.bat [c++17|c++20]
sh tests/build_and_run_linux.sh
```

Both build and run two programs and need no SDK and no Steam client:

- `steam_null_tests`: `steam.cpp` with the null driver. Every call is safe and reports "not available" before `Init`, after it, and after `Shutdown`.
- `steam_logic_tests`: `steam.cpp` with a fake driver. The three `Init` results, a second `Init`, restart after `Shutdown`, overlay events and a callback that shuts the module down, restarts it, pumps or removes itself, the stats schedule with an injected clock, an unlock repeated every frame, a store that keeps failing, bad names and null pointers, the cloud size limits.

Each prints `<n> checks, 0 failures`, then a `SKIP` line for the real backend. On Linux the CMake build runs the same two through `ctest` (`-DBUILD_TESTING=ON`).

## Rules and traps

- **Never commit Valve's SDK**, in this repository or in a public program: no header, no library, no copied declaration. It is proprietary. `steam/sdk/` is git-ignored here as a guard. The SDK lives outside the repository and the build points at it.
- **GPL code cannot be linked with Valve's SDK.** In this repository that is `rawinput.h`, `rawinput.cpp` and `sys_input.h`, and what includes them: `input\input_backend_native.cpp` and the Linux evdev keyboard and mouse files in `input\linux\`. A Steam program takes keyboard and mouse from the `window` module's events; gamepads through `input` are fine. A GPL program cannot use the real backend at all.
- **Call `Init` before creating the renderer device**, so the overlay can hook it, and keep presenting frames while the overlay is open. A program that draws only on demand presents while `OverlayNeedsPresent()` is true.
- **`Relaunching` means exit at once.** Steam starts the program again through the client.
- **`steam_appid.txt`** beside the executable is for development only and is never shipped. The upload templates exclude it.
- **When stats are sent.** `UnlockAchievement`, `ClearAchievement`, `SetStatInt` and `SetStatFloat` change Steam's local copy. `Pump` sends the changes: after an achievement change on the next `Pump`, otherwise at most once every 60 seconds (the first send of a session is not delayed). `Shutdown` sends what is pending. `StoreStatsNow()` forces a send, for example at the end of a level; it is not rate-limited, so never call it every frame.
- **Unlocking every frame is safe.** An unlock of an achievement that is already unlocked returns true and sends nothing.
- **A send that Steam refuses at once** is logged and tried again 60 seconds later, never every frame, even when more achievements unlock meanwhile. A send that Steam accepts and rejects later (it reports that through a callback) is not handled yet; that belongs to the real backend.
- **The overlay callback runs inside `Pump`**, after Steam's own callbacks have returned, so it may call anything in `steam.h`, `Shutdown` included.
- **Cloud writes** are whole files from 1 byte to 100 MiB; an empty or larger write is refused with a log line. `CloudRead` leaves the vector empty on failure.
- **A missing Steam library stops the program.** A build with the real backend imports `steam_api64.dll` / `libsteam_api.so` in the normal way and does not start without it. A release for another store is a second build with the null driver. One binary for both is not supported.
- **Ship the library beside the executable:** `steam_api64.dll` on Windows; `libsteam_api.so` on Linux, linked with rpath `$ORIGIN`.
- **Linux builds for Steam target Valve's Steam Linux Runtime**, not a Flatpak or an AppImage.
- One owner thread. One Steam connection per process.
- An unavailable call returns false or 0 and logs nothing; `Init` logs one line saying why.

## Cloud saves

Steam Auto-Cloud is the first choice and needs no code: on the partner site (Steam Cloud settings) name a save folder under one of Steam's roots and a file pattern, once for Windows and once for Linux, and Steam syncs those files before the game starts and after it exits. The program only has to save into that folder on each system. Use `UserId()` in the path if several accounts share one machine.

The four `Cloud*` calls are for a program that wants to control each file itself. A program uses one way or the other for a given file, not both.

## What a full release needs

Outside this module, on the Steamworks partner site and with Valve's tools. Valve's documentation is the reference for all of it, including fees and waiting periods.

- A Steamworks partner account, the app, its store page, art and pricing, and Valve's review of the store page and of the build.
- Achievements and stats defined on the partner site under the same API names the program passes.
- One depot per system and an upload with SteamPipe (`packaging\`).
- For Steam Deck: controller support through the `input` module, a sensible default resolution, no launcher window, readable text.

In code, later, behind the same header: Steam Input and controller glyphs, the on-screen keyboard for text fields, rich presence, leaderboards, DLC checks, Workshop, lobbies and networking.
