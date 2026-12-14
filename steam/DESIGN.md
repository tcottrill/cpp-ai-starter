# steam module: design

Date: 2026-12-14. Status: approved by the maintainer; phase 1 (no SDK) is built, phase 2 (the real backend) waits for the Steamworks SDK. Where this text and `steam.h` differ, `steam.h` is right; the differences are listed under "Changed while building phase 1".

## Intent

A program built on the modules in this repository should be able to ship on Steam, on Windows and Linux, with a small amount of code. The maintainer asked for a thin layer that is a good start: start-up, the overlay, achievements and cloud saves. It is not a wrapper for the whole Steamworks SDK.

## Goals

- One Valve-free header, `steam.h`. A program that includes it compiles and runs whether or not the Steamworks SDK is present, and whether or not the Steam client is running.
- Start-up done correctly: the relaunch-through-Steam check, init, the per-frame callback pump, shutdown.
- Overlay: the program can tell when the overlay opens and closes (to pause and to release input), and can ask whether the overlay needs a frame presented.
- Achievements and stats: unlock, read, progress, integer and float stats, with the store call batched by the module.
- Cloud: Steam Auto-Cloud is the documented default (no code). The module also exposes four small file calls on Steam Remote Storage for a program that wants to control it.
- This repository, its tests and its CI never need the SDK.
- Templates for the SteamPipe upload (`app_build.vdf`, `depot_build.vdf` for a Windows and a Linux depot) and a README section that lists what a full release needs outside the code.

## Non-goals

- Steam Input, controller glyphs, the on-screen keyboard, rich presence, leaderboards, DLC, Workshop, lobbies, networking, microtransactions, the DRM wrapper. Each can be added later behind the same header.
- Library art for non-Steam shortcuts (what AAE's `install_steam_art.py` does). A published game gets its art from the partner site.
- Choosing where a program saves its files.

## Anti-goals

- No file from Valve's SDK is ever committed here: no header, no library, no copied declaration. The SDK is proprietary.
- No Valve type or header leaks through `steam.h`.
- A program must never fail to start, or behave differently in play, because Steam is absent. Every call is safe before `Init`, after a failed `Init`, and in the no-SDK build.

## Constraints

- Follows the repository's module shape (AGENTS.md, "Adding a module"): folder `steam`, `README.md`, tests run from `tests\build_and_run.bat`, MIT SPDX line in each file, rows in AGENTS.md, the root `README.md` and `llms.txt`, no machine paths. `python tools/check_index.py` must pass when the module is complete.
- C++17, standard library only in the Valve-free files. No dependency on other modules. Logging goes through a callback (`stm::SetLogCallback`), the same pattern as `window`.
- One owner thread. One Steam connection per process (Valve's rule).
- `rawinput.h`, `rawinput.cpp` and `sys_input.h` are GPL-3.0-or-later and cannot be linked into a program that links Valve's SDK. The README must say so. A Steam program takes keyboard and mouse from the `window` events until those files are rewritten. `input\input_backend_native.cpp` and the Linux evdev keyboard and mouse files include `sys_input.h`, so they are out too; gamepads through `input` are fine.

## Approaches considered

1. **Compile against the SDK behind a Valve-free header. Chosen by the maintainer.** One backend file includes Valve's headers from a path the program supplies; a second backend is the no-Steam build. Valve's headers absorb SDK version changes, and this is the path Valve supports.
2. **Load `steam_api64.dll` / `libsteam_api.so` at run time through the flat C API**, as `vk_core` does with Vulkan. Nothing from Valve is needed to compile, but the module would hand-declare function names, interface version strings and callback struct layouts, which change between SDK releases. The program needs the SDK anyway to ship the library. Rejected: small gain, real risk of silent breakage.

## Design

### Files

| File | Job |
|---|---|
| `steam.h` | The public API, namespace `stm`. No Valve types. |
| `steam.cpp` | All logic that does not need Valve: state, the dirty flag and rate limit for storing stats, argument checks, logging. Talks to a driver. |
| `steam_driver.h` | Internal interface between `steam.cpp` and a backend. Plain C++ types only. |
| `steam_driver_sdk.cpp` | The real backend. The only file that includes `steam/steam_api.h`. |
| `steam_driver_null.cpp` | The no-Steam backend. Every call reports "not available". |
| `CMakeLists.txt` | Target `shared_steam` for Linux. `STEAMWORKS_SDK_DIR` set: real backend and link `libsteam_api.so`. Not set: null backend. |
| `packaging\` | `app_build.vdf`, `depot_build_windows.vdf`, `depot_build_linux.vdf` templates with placeholders, and a short upload note. |
| `tests\` | See Tests. |
| `README.md` | Entry points, integration, the release checklist, rules and traps. |

A program compiles `steam.cpp` plus exactly one driver file.

### Public API (namespace `stm`)

Lifetime:

- `void SetLogCallback(LogFn fn, void* user)`.
- `InitResult Init(const InitInfo& info, std::string* reason = nullptr)`. `InitInfo` holds `uint32_t appId` and `bool relaunchThroughSteam` (default true). Results: `Ok`; `Unavailable` (client not running, app not owned, or the null backend; the program carries on without Steam); `Relaunching` (Steam is starting the program again; the caller must exit at once).
- `void Pump()` once per frame: runs Steam callbacks and performs a pending stats store.
- `void Shutdown()`.
- `bool Available()`.
- `uint64_t UserId()` (0 when unavailable), `bool RunningOnSteamDeck()`.

Overlay:

- `bool OverlayActive()`.
- `void SetOverlayCallback(OverlayFn fn, void* user)`, called from `Pump` when the overlay opens or closes.
- `bool OverlayNeedsPresent()`, for a program that does not draw every frame.

Achievements and stats:

- `bool UnlockAchievement(const char* apiName)`, `bool IsAchievementUnlocked(const char* apiName, bool* out)`, `bool ClearAchievement(const char* apiName)` (development).
- `bool IndicateAchievementProgress(const char* apiName, uint32_t current, uint32_t max)`.
- `bool SetStat(const char* name, int32_t v)`, `bool SetStat(const char* name, float v)`, and the two `GetStat` forms.
- A successful unlock or `SetStat` marks the stats dirty. `Pump` sends them with one store call, no more often than a fixed interval (builder picks it; about one minute, except that an achievement unlock is sent on the next `Pump`). `Shutdown` sends anything still dirty. `void StoreStatsNow()` forces it.

Cloud:

- `bool CloudEnabled()` (enabled for the account and for the app).
- `bool CloudWrite(const char* name, const void* data, size_t size)`, `bool CloudRead(const char* name, std::vector<uint8_t>* out)`, `bool CloudExists(const char* name)`, `bool CloudDelete(const char* name)`.
- The README presents Auto-Cloud as the first choice and explains the save-folder roots to enter on the partner site for Windows and Linux.

Every function returns false, 0 or `Unavailable` when Steam is not available, and logs nothing in that case after the one line `Init` logged.

### Rules the README must state

- Call `Init` before creating the renderer device, so the overlay can hook it. Keep presenting frames while the overlay is open.
- `steam_appid.txt` beside the executable is for development only and is never shipped.
- The SDK lives outside the repository. The program's build points at it (`STEAMWORKS_SDK` environment variable for the `.bat` scripts, `STEAMWORKS_SDK_DIR` for CMake). `steam\sdk\` is added to `.gitignore` as a guard.
- Ship `steam_api64.dll` beside the Windows executable. On Linux ship `libsteam_api.so` beside the executable and link with rpath `$ORIGIN`.
- Linux builds for Steam target Valve's Steam Linux Runtime, not a Flatpak or AppImage.
- A program built with the real backend imports the Steam library in the normal way, so it does not start when `steam_api64.dll` / `libsteam_api.so` is missing. A release for another store is a second build with the null driver. One binary for both is not supported.
- The GPL constraint above. It also means a GPL program (AAE is one) cannot use the real backend at all.

### Tests

- `tests\build_and_run.bat [c++17|c++20]` (MSVC) and a `g++` line or shell script for Linux. No SDK, no Steam client:
  - `steam_null_tests`: `steam.cpp` + the null driver. Every call is safe and reports unavailable, before and after `Init` and after `Shutdown`.
  - `steam_logic_tests`: `steam.cpp` + a fake driver defined in the test. Covers the init results, the overlay callback, dirty and rate-limited stats storing, the store at shutdown, argument checks (null and empty names), cloud call pass-through.
- With `STEAMWORKS_SDK` set, the script also compiles `steam_driver_sdk.cpp` (compile only) and builds `steam_hand_test`; without it, that step prints SKIP, not PASS.
- `steam_hand_test`: a small windowed program on the `window` module, run by hand with the Steam client open against Valve's public test app (app id 480). It shows the overlay opening and closing, unlocks and clears one of that app's achievements, and writes, reads and deletes one cloud file. The README gives the steps. This is the only check of the real backend.
- Linux in this work: the no-SDK tests run under WSL, and with the SDK present the CMake build compiles the real backend and builds `steam_hand_test`. WSL cannot run a Steam client with an overlay, so running the hand test on Linux is a hand check for the maintainer on the SteamOS machine. The README records the state plainly (Linux real backend compiled, not yet run) until that is done.

## Changed while building phase 1

- The stat functions are `SetStatInt`, `SetStatFloat`, `GetStatInt`, `GetStatFloat`, not two overloaded pairs: `SetStat(name, x)` did not compile for `x` of type `size_t`, `uint32_t`, `double` and others.
- `UnlockAchievement` of an achievement that is already unlocked (and `ClearAchievement` of a locked one) returns true and marks nothing dirty. Steam reports success for a repeat unlock, so a game that unlocks every frame while a condition holds would otherwise store every frame.
- After a failed store, an achievement change no longer sends at once; everything waits the full 60 s interval.
- The driver's overlay sink only queues. `Pump` delivers the events to the program's callback after the driver's `RunCallbacks` has returned, because Steam does not allow a shutdown or a nested dispatch inside its callback dispatch.

## Notes for phase 2 (from the review of phase 1)

- Steam's store call returns false only when stats are not loaded or the user is not logged on. A rejected store arrives later through Steam's "stats stored" callback with a failure result. The driver interface needs a result sink for that, and `steam.cpp` must keep the changes pending until it reports success. `steam.h` does not change.
- On SDKs before 1.61 the achievement and stat calls fail until the "stats received" callback has arrived, and `steam.h` has no "stats ready" query. Require SDK 1.61 or later, or add that state to the driver.
- Check the three upload templates against a real upload: whether `BuildOutput` should use a forward slash for `steamcmd` on Linux, and what a relative `ContentRoot` in a depot file is relative to.

## Left to the builder

- The exact driver interface, and the clock used for the rate limit (it must be injectable so the logic tests do not sleep).
- The minimum SDK version, decided by reading the SDK the maintainer supplies. Newer SDKs removed the need to request current stats at start-up; the driver must match the SDK it is built against and the README must name the version it was checked with.
- How `steam_hand_test` draws (the smallest thing that gives the overlay a frame to hook).
- The wording of the README release checklist. Fees and waiting periods are not quoted; the README points at Valve's documentation.

## Calls made by the designer, not by the maintainer

- Module name `steam`, namespace `stm`.
- The split of logic from the driver, so the logic is tested without Valve.
- Including the four Remote Storage file calls as well as documenting Auto-Cloud.
- `UserId`, `RunningOnSteamDeck` and `OverlayNeedsPresent` in the first version.
- No dependency on `sys_log`; a log callback instead.
- Non-Steam releases use the null driver in a second build; no delay-load or run-time probe.
- The Linux real backend is compiled here and run by hand later on the SteamOS machine.

## Two phases

The maintainer does not have the Steamworks SDK yet (2026-12-14), so the work is split.

1. **Now, no SDK:** `steam.h`, `steam.cpp`, `steam_driver.h`, the null driver, both test programs, the Linux `CMakeLists.txt` with its null branch, the packaging templates, the README and the index rows. After this phase a program can already call the whole API and ship a no-Steam build.
2. **When the SDK is on the build machine:** `steam_driver_sdk.cpp`, the SDK branch of the build scripts, `steam_hand_test`, and the hand run. The README says "real backend not written yet" until then.

`steam_driver.h` is internal, so phase 2 may change it freely to fit the SDK; only `steam.h` is fixed by phase 1. The first program and its renderer (OpenGL or Vulkan) decide how the hand test draws and are asked for at the start of phase 2.
