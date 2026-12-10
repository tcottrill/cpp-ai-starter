# input (gamepads and joysticks)

Gamepad and joystick layer for C++17 programs on Windows (XInput, DirectInput,
WinMM) and Linux (raw evdev). It exposes one Allegro-4-style data model
(`joy[]`, `num_joysticks`, `joy_x`, `joy_b1`, ...) and one set of stable device
ids, whichever backend is underneath. It was extracted from AAE; this folder is
the master copy. It links no SDL on any platform (the `sdl_gamepad_db_*` headers
are plain data tables).

License: MIT. Copyright Tim Cottrill.

## Files

| File | Platform | Purpose |
|---|---|---|
| `joystick.h` | neutral | The public API and a usage guide at the top. Needs only `<cstdint>`; no Windows headers. |
| `Joystick.cpp` | Windows | The backend: XInput, DirectInput and WinMM, hotplug, chords, rumble. |
| `linux/evdev_joystick.cpp` | Linux | The same `joystick.h` contract over `/dev/input/event*`. |
| `linux/evdev_device.h`, `linux/evdev_device.cpp` | Linux | One evdev node: probing, force feedback, keyboard LEDs. Private to the Linux backend. |
| `linux/evdev_input.h`, `linux/evdev_input.cpp` | Linux | The keyboard and mouse backend: implements `shared\rawinput\sys_input.h` (`key[]`, `mouse_b`, per-device keyboards and mice, callbacks) plus the keyboard LED calls. See "Linux keyboard and mouse" below. |
| `linux/evdev_keymap.h`, `linux/evdev_keymap.cpp` | Linux | Linux `KEY_*` to `AAEKEY_*` table with a startup coverage report. Private to `evdev_input.cpp`. |
| `joy_log.h`, `joy_log.cpp` | neutral | Internal logging: bounded `printf` macros to the log callback. Hosts do not include `joy_log.h`. |
| `joy_shape_pass.h`, `joy_shape_pass.cpp` | neutral | The shared shaping pass (dead zone, saturation, calibration) run after every poll. |
| `device_class.h`, `device_class.cpp` | neutral | Gamepad / arcade encoder / analog stick classification by USB id. |
| `pad_map.h`, `pad_map.cpp` | neutral | Canonical button order, Sony remapping, chord confirmation, ignore-list tokens, device identity. |
| `pad_db.h`, `pad_db.cpp` | neutral | SDL `gamecontrollerdb` mapping-string parser and layouts. |
| `sdl_gamepad_db_windows.h`, `sdl_gamepad_db_linux.h` | data | Built-in mapping tables (Windows and Linux sections). |
| `tests\` | Windows | `test_device_class.cpp`, `test_joy_shape_pass.cpp`, `pad_map_tests.cpp`, `test_joy_log.cpp`, `joystick_smoke.cpp`, `microtest.h`, `build_and_run.bat`; Linux: `linux_input_smoke.cpp`, `build_and_run_linux.sh`. |

## Dependencies

* `shared\stick_shape` (`stick_shape.h`, `stick_shape.cpp`), by include path. It
  is not copied here; add `shared\stick_shape` to the include path and compile
  `stick_shape.cpp` into the program.
* `shared\rawinput\sys_input.h`, by include path, for the Linux keyboard and
  mouse backend only (`evdev_input.cpp`, `evdev_keymap.cpp`). It is the neutral
  keyboard/mouse contract and is not copied here; add `shared\rawinput` to the
  include path (the joystick code does not need it).
* Nothing else from a host program: no logger, no window helper, no settings
  store. Hooks are the setters below.
* Windows link libraries are pulled in by `#pragma comment`: `dinput8`,
  `dxguid`, `hid`, `winmm`, `xinput` (`xinput9_1_0` with `WIN7BUILD`). Link
  `user32` as usual. Linux needs only libstdc++.

## Vendoring

Copy the folder into the program unchanged (root files plus `linux\`). Fix this
master first, run the tests, then copy; never edit a vendored copy. Compile
`joy_log.cpp`, `joy_shape_pass.cpp`, `device_class.cpp`, `pad_db.cpp`,
`pad_map.cpp` and `stick_shape.cpp` everywhere; add `Joystick.cpp` on Windows,
or `linux/evdev_joystick.cpp` and `linux/evdev_device.cpp` on Linux (include
path `linux` is not needed; they include each other by name). For keyboards
and mice on Linux also compile `linux/evdev_input.cpp` and
`linux/evdev_keymap.cpp`, with `shared\rawinput` on the include path.

## Quick start

```cpp
#include "joystick.h"

static void on_log(int level, const char* msg)      // 0 info, 1 warning, 2 error
{
    std::printf("[input %d] %s\n", level, msg);
}

joystick_set_log_callback(on_log);   // optional; default is silent
joystick_set_window(hwnd);           // Windows, optional; before install_joystick()
joystick_set_ignore_list(iniValue);  // optional hooks, all before install
install_joystick();                  // returns 0, even with no pad attached

// every frame
poll_joystick();
if (joy_left || joy_b1) { /* player 1 */ }
if (joystick_check_combo(0, JOY_COMBO_PAUSE)) toggle_pause();

remove_joystick();
```

`joystick.h` has the full guide (data model, button order, hotplug, chords,
thresholds, device ids `DI:{guid}`, `XINPUT:n`, `XINPUT:vvvv:pppp`, `WINMM:n`).

### The setters a host provides

| Function | Purpose |
|---|---|
| `joystick_set_log_callback(fn)` | Receives every status line as `(level, message)`; level 0 info, 1 warning, 2 error. The text is formatted into a 1024-byte buffer and truncated if longer. The pointer is atomic, safe to set before install and to read from the polling thread. Without a callback nothing is logged. |
| `joystick_set_window(hwnd)` | Windows: the main window (an `HWND` as `void*`) for DirectInput's cooperative level (`DISCL_BACKGROUND | DISCL_NONEXCLUSIVE`). Call before `install_joystick()`. If it is not set, or the handle is no longer a window, the library uses a foreground window of its own process, else the desktop window. Empty on Linux. |
| `joystick_set_ignore_list`, `joystick_set_steam_hide_env`, `joystick_set_axis_fuzz_clear`, `joystick_set_mapping_sources` | Settings the host reads from its own ini and environment and hands down (see `joystick.h`). |
| `evdev_set_mouse_pos_callback(cb)` | Linux keyboard/mouse backend: `void cb(int* x, int* y)` writes the pointer position in client coordinates; `get_mouse_win()` returns it. Atomic pointer, may be set at any time. With none set, `get_mouse_win()` returns the backend's own accumulated pointer position (same as `GetMouseX()`/`GetMouseY()`). |

### Linux keyboard and mouse

`evdev_input.cpp` implements the `shared\rawinput\sys_input.h` contract over
`/dev/input/event*`, so a program written against `sys_input.h` (`key[]`,
`mouse_b`, `get_mouse_mickeys`, the `RawInput_Get*` per-device calls and the
callbacks) runs unchanged on Linux. Its entry points are declared in
`linux/evdev_input.h`:

```cpp
#include "linux/evdev_input.h"

joystick_set_log_callback(on_log);        // the one log sink for the whole library
evdev_set_mouse_pos_callback(my_pos);     // optional
EvdevInput_Initialize();                  // false only if no device could be opened
// every frame, on the same thread: there is no worker thread
EvdevInput_Poll();
RawInput_Shutdown();                      // closes every device
```

Keyboard LED lamps (`osd_led_service_start/stop`, `osd_set_leds`,
`osd_get_leds`) are in the same file and declared in `evdev_input.h`. They need
only this backend's open devices. The LED service saves each keyboard's LEDs on
start and restores them on stop and while paused; do not call it from a test.
Nothing grabs a device (no `EVIOCGRAB`).

### Names

The chord bits are `JOYBTN_*` (values are XInput's). The old `AAE_JOYBTN_*`
spellings remain as aliases unless `JOYSTICK_NO_LEGACY_AAE_NAMES` is defined
before including `joystick.h`.

## Tests

```
tests\build_and_run.bat          (MSVC; optional argument c++20)
```

It compiles every Windows source of the library on its own (`/W4`), builds and
runs `test_device_class`, `test_joy_shape_pass`, `pad_map_tests`,
`test_joy_log` and the headless `joystick_smoke` (installs the driver, polls
five times, prints the driver and device list, removes it; no window, no
input sent; exits 0 with or without controllers). Output goes to
`tests\build\`, which is not kept. The exit code is nonzero on any failure.

On Linux (needs g++ and the kernel headers), from WSL or a Linux shell:

```
wsl -e sh /path/to/shared/input/tests/build_and_run_linux.sh
```

(In Git Bash set `MSYS_NO_PATHCONV=1` first, or the path is rewritten.) It
syntax-checks every Linux source with `-Wall -Wextra`, builds and runs the
three unit tests, `test_joy_log`, `joystick_smoke` (evdev joystick backend) and
`linux_input_smoke` (keyboard/mouse backend: initialize, poll five times,
check the mouse-position fallback and callback, shut down), then deletes its
build folder. Include paths used: this folder, `linux`, `..\rawinput`,
`..\stick_shape`. The smoke programs exit 0 with no devices or no permission
to read `/dev/input`.

## Not included

* Windows keyboards and mice: `shared\rawinput`.
* Per-device settings storage and the player-assignment UI: the host owns them
  and feeds `joystick_set_ignore_list` and friends; the library only reports
  ids (`joystick_get_id`, `joystick_get_settings_id`).
* Log message text is unchanged from AAE, so a few lines still say
  "aae.ini [input] joystick_ignore" or "aae.ini [input] linux_axis_fuzz".
