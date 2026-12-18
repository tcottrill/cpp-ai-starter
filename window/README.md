# window

A game window and platform entry layer with no game in it. Win32 (Windows 10
1703 or later, x64, C++17) and Linux, where an X11 backend and a native Wayland
backend (over the sibling `native_window` module) are chosen at run time. The
Linux code comes from the window code of AAE and two other programs; the
field lessons behind it are in `linux/LESSONS.md`.

Master copy: `shared\window\`. Programs vendor a copy.

## What it does

- One borderless-fullscreen-capable window behind a platform-neutral contract
  (`sys_window.h`: `ISystemWindow`, `IPresentSurface`, `IWindowEvents`).
- Per-Monitor V2 DPI awareness, with the client area kept at the same pixel
  size when the window moves between monitors.
- Stable monitor selection (through `monitor_select`), refit on display
  changes, recovery when a monitor is unplugged.
- Frames keep running while the user drags or resizes the window.
- Cursor confinement that only applies while the window is active.
- Accessibility shortcut prompts and display sleep suppressed only while the
  window is active, and always handed back.
- Pointer and key input as events: `OnKeyDown` / `OnKeyUp` (key codes are the
  `WKEY_*` values of `window_keys.h`, the Windows virtual-key codes on every
  platform), `OnPointerMove`, `OnPointerButton` (`PointerButton`), `OnPointerWheel`
  (1.0 = one notch) and `OnPointerHover`. On focus loss every key and button
  reported down is reported up first. `OnPointerRelative` (unaccelerated
  motion) is part of the contract but Win32 never sends it: use raw input
  through the message hook.
- The system clipboard (`GetClipboardText`, `SetClipboardText`) and files dropped on
  the window (`IWindowEvents::OnFilesDropped`).
- The standard pointers (`SetCursorShape`: arrow, text beam, resize in four
  directions, move), taken from the user's cursor theme.
- A custom cursor image (`SetCursorImage`, premultiplied ARGB, real system
  cursor) and a starting cursor state (`WindowConfig::cursorVisible`).
- OpenGL swap and Vulkan surface creation without the caller naming a
  platform type.
- Whether the display under the window has HDR on, and its peak brightness
  (`IPresentSurface::QueryDisplayHdr`).

It never topmost-pins the window, owns `main`, reads a config file, or
includes a game, UI, input, audio or renderer header.

## Files

| File | Purpose |
|---|---|
| `sys_window.h` | The contract. The only header most code includes. No platform types |
| `window_keys.h` | `WKEY_*` key codes (the Windows virtual-key values). No platform types |
| `window_layout.h/.cpp` | Pure rect math (window rects, aspect fit, resize constraint). No platform headers |
| `window_args.h/.cpp` | Generic command-line flags into `WindowConfig`. No platform headers |
| `display_refresh.h` | Refresh rate of the display a window is on |
| `win32/win32_private.h` | Win32-only: `win_get_window()`, `IWin32MessageHook`, RECT conversions |
| `win32/win32_window.*` | The Win32 window and its window procedure |
| `win32/win32_dpi.*` | DPI awareness, frame metrics, Windows 11 frame queries |
| `win32/win32_system_settings.*` | Accessibility prompts and keep-awake |
| `win32/win32_args.*` | The command line as UTF-8 `argv` |
| `win32/display_refresh_win32.cpp` | Win32 implementation of `display_refresh.h` |
| `linux/linux_private.h` | Linux-only API: backend choice, GL request and context, X11 handles, icon, crash restore. No platform headers |
| `linux/linux_backend.cpp` | `GetSystemWindow()` on Linux, backend choice and fallback, the environment report |
| `linux/linux_backend_choice.*` | The backend choice as a pure function (unit-tested) |
| `linux/x11_window.*`, `x11_input.cpp`, `x11_text.*` | The X11 window, event pump, keyboard, text and pointer |
| `linux/x11_cursor.*` | X11 cursor hiding, confinement, priming and restore. One unit, so the lessons stay together |
| `linux/x11_monitors.*`, `x11_present.*`, `x11_libs.*` | XRandR monitors and work area, GLX and Xlib Vulkan surface, the `dlopen`ed extension libraries |
| `linux/wayland_window.*` | The Wayland window over `native_window`, with EGL and the Wayland Vulkan surface |
| `linux/linux_keys.*` | XKB keysym and evdev code to `WKEY_*` (unit-tested) |
| `linux/linux_system_settings.*`, `display_refresh_linux.cpp` | Keep-awake, emergency restore, refresh rate |
| `linux/LESSONS.md` | The Linux field lessons by symptom, and the hand checklist |
| `CMakeLists.txt` | Linux build: target `shared_window` and the Linux tests |
| `tests/` | Unit tests, a game-free test host, and a live-window probe (Windows); `linux_*` tests, the Linux host and `linux_example_main.cpp` (Linux) |

Depends on: the C++ standard library. On Windows also `monitor_select` (shared
module) and `user32 gdi32 shell32 shcore dwmapi dxgi`. On Linux: Xlib, GL, and
for the Wayland backend the sibling `native_window` module with
`wayland-client`, `wayland-cursor`, `wayland-egl`, `xkbcommon` and EGL (see
"Linux dependencies").

## Rules the module follows

- **Sizes are the client area in physical pixels.** 1920x1080 means 1920x1080
  real pixels on any monitor at any display scaling. The module never
  multiplies by the DPI scale; `WindowState::dpiScale` is there for your UI.
- **DPI awareness is `WindowConfig::dpiAware`** (default on), applied at
  `Create`. Do not also declare it in the manifest unless you never want it
  off: a manifest setting cannot be changed at run time.
- **Config in, state out.** `WindowConfig` is what you ask for and is never
  written by the window. `WindowState` (through `State()`) is what is true now.
- **The window never calls your code except through `IWindowEvents`** and, on
  Windows, the optional `IWin32MessageHook`.

## Linux behavior

What differs from Windows, or is only true on Linux:

- **Backend choice.** Two backends, X11 and native Wayland. Auto picks Wayland
  when `WAYLAND_DISPLAY` is set and the session is not gamescope
  (`GAMESCOPE_WAYLAND_DISPLAY` set, or `XDG_CURRENT_DESKTOP` containing
  `gamescope`); otherwise X11. A Wayland connect or create failure falls back
  to X11 with a warning. A build without the Wayland backend says so once. The
  program can state a preference with `LinuxWindow_SetBackendPreference`
  before `Create`, or pass `-x11` / `-wayland` through `LinuxWindow_ApplyArgs`
  (last one wins). The environment variable `SHARED_WINDOW_BACKEND=x11|wayland`
  overrides the preference, for trying the other path on a shipped build.
  `LinuxWindow_ActiveBackend()` reports what was created.
- **First log lines.** `Display backend: <name> (<reason>)`, then one line with
  `XDG_SESSION_TYPE`, `XDG_CURRENT_DESKTOP`, `WAYLAND_DISPLAY` and, on X11,
  whether the X server is XWayland. Read them first when debugging.
- **Sizes are physical pixels on both backends.** On Wayland the request goes
  out as `pixels / scale` logical and `WindowState` reports the framebuffer
  size the compositor actually gave. `dpiScale` comes from `Xft.dpi` on X11
  and from the configure scale on Wayland, with `OnDpiChanged` on a change.
- **Ignored on Linux:** `dpiAware`, `suppressAccessibilityPrompts`,
  `disableNC`, `disableRoundedCorners`, `iconResourceId`. `OnModalFrame` is
  never called (there is no modal drag loop).
- **Wayland and placement.** The compositor places windows. `center` and the
  starting monitor number are ignored. `startingMonitorId` is an output name
  and is the fullscreen output hint only. A size the usable area cannot hold is
  refit to the compositor's bounds.
- **`WindowState` on Wayland.** `minimized` is always false. `windowedRect` is
  `{0, 0, width, height}` of the last windowed size.
- **`lockAspect` is X11 only** (`PAspect`). Wayland has no equivalent.
  `minClientWidth/Height` and `resizable` work on both.
- **`SetMousePos` is a logged no-op on Wayland.** Wayland gives clients no way
  to move the pointer. On X11 it is a warp.
- **Monitors on X11.** Numbered 1 = primary, then left to right. The id is the
  output name, plus the EDID serial when there is one. The window is centered
  in the chosen monitor's part of the work area.
- **Keep-awake** is idle-inhibit on Wayland and `XScreenSaverSuspend` on X11.
- **evdev is for gamepads and joysticks only.** Keyboard, text and mouse come
  from the window on both backends, so a game needs no evdev for them (udev
  makes gamepad nodes readable by the user; keyboards and mice are not).
  Relative motion on X11 needs `libXi`, and on Wayland the compositor's
  relative-pointer protocol; without it `OnPointerRelative` is never called
  and the log says so. It is delivered only while the window has focus.
- **Text input and the locale.** X11 text goes through an X input method,
  which needs a locale. If the program has left `LC_CTYPE` at "C", the module
  calls `setlocale(LC_CTYPE, "")` once and logs it; a program that sets its
  own locale first is left alone. A key with no `WKEY_*` value sends no
  `OnKeyDown`, but the text it types still arrives through `OnTextInput`.
- **`OnResize` is the swapchain signal on Wayland.** A Wayland resize does not
  make a Vulkan swapchain report out-of-date, so rebuild it in `OnResize`,
  with the extent from `Presentation()->GetDrawableSize`.
- **Title and class.** The title is UTF-8. `nativeClassName` is the X11
  `WM_CLASS` and the Wayland app id: it must match the `.desktop` file name.
- **Key codes** are the same `WKEY_*` values as on Windows. Letters come from
  the physical key when the layout is not Latin, so shortcuts work on any
  layout.

## Integrating into a program

1. Add the files to your build. Include paths: this folder (and `win32/` is
   reached as `"win32/..."`). Vendor `monitor_select` next to it on Windows. On
   Linux use the `CMakeLists.txt` here (`add_subdirectory`, target
   `shared_window`) and vendor `native_window/` beside this folder for the
   Wayland backend.
2. Write a portable `AppMain(int argc, char** argv)`:
   - fill a `WindowConfig` (from your own ini file or defaults), then call
     `WindowArgs_Apply` for the generic flags, then apply your own flags;
   - `Window_SetLogCallback(...)` so the module's lines reach your log;
   - `GetSystemWindow().Create(config, &events)`;
   - start input, audio and the renderer;
   - loop: `while (window.PumpEvents()) RunFrame();`
   - shut down in reverse, `Destroy()` the window last (the renderer needs it),
     and return `window.ExitCode()`.
3. Implement `IWindowEvents`. At minimum `OnResize` and `OnModalFrame` (call
   the same `RunFrame` the loop calls, so the game does not freeze while the
   window is dragged). Guard `RunFrame` against re-entry. Input comes through
   `OnKeyDown`/`OnKeyUp` (compare with `WKEY_*` from `window_keys.h`, never
   with `VK_*`, so the code builds on every platform) and the `OnPointer*`
   events; a program that already reads input through a message hook can
   ignore them. To show your own pointer image call
   `GetSystemWindow().SetCursorImage(argb, w, h, hotX, hotY)` (nullptr
   restores the default), and for a standard pointer `SetCursorShape(PointerShape::...)`
   (an image wins over it); a program that answers `WM_SETCURSOR` in its hook
   keeps doing so, the hook runs first.
4. Add one entry file per OS. On Windows: `wWinMain` calls
   `Win32_BuildUtf8Args` and then `AppMain`. On Linux: a plain `main(argc,
   argv)` that calls `AppMain`; before `Create`, `AppMain` may call
   `LinuxWindow_ApplyArgs(argc, argv)` (`-x11`, `-wayland`) from
   `linux/linux_private.h`. `tests/linux_example_main.cpp` is a complete
   60-line example: log callback, config, events, create, loop, destroy.
5. On Windows, if you use raw input or a custom cursor, install an
   `IWin32MessageHook` and route `WM_INPUT`, `WM_DEVICECHANGE`,
   `WM_SETCURSOR` to your own code.
6. Renderers: for Vulkan take the instance extensions from
   `Presentation()->RequiredVkInstanceExtensions` and the surface from
   `CreateVkSurface`; for OpenGL create the context on `win_get_window()` (the
   class has a private DC) and present with `Presentation()->SwapBuffers()`.
   On Linux the module creates the OpenGL context itself, because the X11
   visual must be chosen before the window exists and Wayland needs EGL. Call
   `LinuxWindow_RequestGl({...})` before `Create` (without it the window has no
   GL visual), then `LinuxGl_CreateContext()` after `Create`, and use
   `LinuxGl_GetProcAddress` for your loader, `LinuxGl_SetSwapInterval` for
   vsync and `Presentation()->SwapBuffers()` to present. On Wayland a resize
   does not make the Vulkan swapchain report out-of-date: treat `OnResize` as
   the signal to rebuild it.
7. To quit, call `RequestQuit(code)`. Calling `PostQuitMessage` directly also
   works.
8. In a crash handler, call `Win32_SetActiveAppSettings(false, true, true)` so
   a crash does not leave the user's accessibility settings changed. On Linux
   call `Linux_EmergencyRestore()`: it opens a fresh X connection and undoes the
   blank cursor on the root window, which outlives the process. It is best
   effort and not async-signal-safe.
9. Linux input: use the `WKEY_*` key codes and the `OnPointer*` events; on
   Linux they replace both evdev keyboard and mouse reading. Keep evdev for
   gamepads and joysticks only. The program keeps its own held-key table from
   `OnKeyDown`/`OnKeyUp` (the `GetKeyState` replacement).

`examples\hello_window\` at the repository root is a complete worked example
for Windows; `tests\linux_example_main.cpp` is the Linux one.

## Command-line flags (`WindowArgs_Apply`)

`-fullscreen`, `-windowed`, `-width N`, `-height N`, `-nocenter`,
`-aspectwindow`, `-aspect N:M`, `-monitor N`, `-monitorid ID`, `-clip`,
`-noclip`, `-disableNC`. `-noclip` is final for the run: nothing later can
confine the cursor, which is what unattended test runs want. On Linux
`-disableNC` has no effect, and `-x11` / `-wayland` belong to
`LinuxWindow_ApplyArgs`, not to `WindowArgs_Apply`.

## Tests

In a program that vendors the module with its test tools:

```
python tools/tests/run_window_layout_tests.py   (unit tests, no window)
python tools/tests/run_window_host_tests.py     (builds the host, live scenarios)
```

In the master: `tests\build_and_run.bat`. The `input` and
`focus-loss-releases` scenarios move the real pointer and press real keys with
`SendInput` (and put them back); they need the interactive desktop and report
SKIP, with the reason, if the desktop will not take injected input.

`tests/window_host.cpp` links only this module and `monitor_select`; its build
is the check that the module has no other dependency.
`tests/window_probe.py game <exe> <window class> [args]` runs the drag-loop
check against a real program that exits by itself.

Not automated (do these by hand when the code changes): drag the window
between monitors with different scaling; resize by each edge; unplug the
monitor the window is on, windowed and fullscreen.

On Linux, from Windows through WSL (Ubuntu), on this machine:

```
wsl.exe -d Ubuntu -- bash -lc "cd /path/to/shared/window && tests/build_and_run_linux.sh"
```

or on a Linux box: `bash tests/build_and_run_linux.sh`. It configures with
CMake and Ninja, builds into `~/build/shared_window` (never beside the
sources), and runs `ctest`: the unit tests (backend choice, key table, UTF-8,
monitor order, `window_layout`, `window_args`, header hygiene) and the
`linux_window_host` scenarios once per backend. The cursor scenarios report
SKIP, with the reason, when another window takes keyboard focus during the
run. Vulkan and GL scenarios SKIP where the driver does not allow them.
`tests/linux_example_main.cpp` is built to show the calls fit together and is
not run.

Not automated on Linux, with the log lines that prove each: the hand checklist
in `linux/LESSONS.md` (SteamOS Game Mode, SteamOS Desktop Mode, Ubuntu GNOME,
two monitors with different scaling, cursor hidden from the first frame).

## Linux dependencies

On Debian or Ubuntu, to build the module, the Wayland backend and the tests:

```
sudo apt install build-essential cmake ninja-build pkg-config \
  libx11-dev libgl-dev libegl-dev \
  libwayland-dev wayland-protocols libwayland-bin libxkbcommon-dev \
  libxfixes-dev libxtst-dev
```

The first line is the toolchain. The second is X11, GL and EGL. The third is
the Wayland client, cursor and EGL libraries, `wayland-scanner`, the protocol
XML and xkbcommon. The last is for the test host only, which links Xfixes and
Xtst directly. The module itself needs none of the last line. Without the
Wayland packages, CMake turns the Wayland backend off (`SHARED_WINDOW_WAYLAND`)
and says so; the module then builds X11 only.

These libraries are loaded at run time with `dlopen` and need no `-dev`
package, with a log line and a reduced feature when one is missing:
`libXfixes.so.3`, `libXtst.so.6`, `libXrandr.so.2`, `libXi.so.6`,
`libXcursor.so.1`, `libXss.so.1` and `libvulkan.so.1`.

## Vendoring

Copy the whole folder. Keep the copy identical to the master: make a change in
the master first, run its tests, then copy it out. Files a program keeps in the
same folder but that come from other masters (`monitor_select.*`,
`utf8conv.h`) follow their own master. On Linux also copy
`shared\native_window\` next to this folder: `CMakeLists.txt`
adds it as `../native_window` and turns the Wayland backend off if it is not
there. `native_window` follows its own master the same way.
