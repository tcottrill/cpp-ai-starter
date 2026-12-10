# rawinput

Windows Raw Input for keyboards and mice, for C++17 programs. It started as
Jay Tennant's original Raw Input wrapper and was extended by Tim Cottrill:
Allegro-style `key[]` / `mouse_b`, full keyboard support, GLFW-style callbacks,
and several mice and keyboards at once. This folder is the master copy; it
replaces the per-program copies of `rawinput.h` / `rawinput.cpp`.

License: MIT. Copyright Tim Cottrill. Original implementation:
Jay Tennant.

## Files

| File | Purpose |
|---|---|
| `sys_input.h` | The platform-neutral contract: key codes (`AAEKEY_*`), callback types, query functions, multi-device API. No `<windows.h>`; compiles on Linux. |
| `rawinput.h` | What a Windows program includes: `<windows.h>`, `sys_input.h`, initialization, `WM_INPUT` handling, settings, the legacy `KEY_*` names, and a usage guide at the top. |
| `rawinput.cpp` | The Windows implementation. Standard library plus Win32 only (`user32`, `advapi32`, `hid`, `cfgmgr32` are linked by `#pragma comment`). |
| `device_names.h`, `device_names.cpp` | Portable helpers that choose a device's display name (usb.ids parsing, VID/PID, name priority). Byte-identical to AAE's. |
| `tests\` | `rawinput_tests.cpp`, `test_device_names.cpp`, `microtest.h`, `build_and_run.bat`. |

No project headers are needed (no logger, no path helper).

## Using it

```cpp
#include "rawinput.h"

// after the window exists
if (FAILED(RawInput_Initialize(hwnd))) return false;

LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
    case WM_INPUT:
        return RawInput_ProcessInput(hWnd, wParam, lParam);
    case WM_ACTIVATEAPP:
        RawInput_SetPaused(wParam == FALSE);     // release everything on focus loss
        break;
    }
    return DefWindowProc(hWnd, msg, wParam, lParam);
}

// optional; it also runs by itself at program exit
RawInput_Shutdown();
```

### Three ways to read input

* **Polling.** `key[vk]`, `mouse_b` (1 left, 2 right, 4 middle), `IsKeyDown()`,
  `IsKeyUp()`, `isKeyHeld()`, `GetMouseX()` and friends, `IsMouseLButtonDown()`.
  `get_mouse_mickeys()` returns the motion since the last call (scaled by
  `set_mouse_mickey_scale`) and resets it; `get_mouse_win()` returns the real
  cursor position in client coordinates.
* **Callbacks.** `SetKeyCallback`, `SetMouseButtonCallback`,
  `SetCursorPositionCallback`: GLFW-style, `mods` is a mask of `RI_MOD_*`.
  The cursor callback receives the accumulated raw position. Pass `nullptr`
  to remove one.
* **Per device.** See below.

`isKeyHeld(vk)` is 0 when the key is up and otherwise counts the press
messages (so it grows with auto-repeat).

### Several mice and keyboards

Every record carries its source device. Besides the merged state that the
functions above read, the library keeps per-device state:

```cpp
int n = RawInput_GetMouseCount();               // up to RI_MAX_MICE (8)
const char* name = RawInput_GetMouseName(i);    // "Ultimarc I-PAC", "NONE" for a bad index
const char* path = RawInput_GetMousePath(i);    // save this
int  now = RawInput_FindMouseByPath(saved);     // current index, or -1 if not attached
get_mouse_mickeys_ex(i, &dx, &dy);              // per device; i = -1 is the merged stream
int  buttons = RawInput_GetMouseButtons(i);     // bit0 left, bit1 right, bit2 middle
int  real = RawInput_MouseSeenInput(i);         // 1 once it has sent input
```

Keyboards have the same set (`RawInput_GetKeyboardCount`, `...Name`, `...Path`,
`RawInput_FindKeyboardByPath`, `RawInput_KeyboardSeenInput`) plus
`RawInput_IsKeyDownEx(i, vk)`; `i = -1` reads the merged `key[]`.

**What a path is.** The operating system's device path
(`\\?\HID#VID_046D&PID_C077#7&2f4c...#{...}`) with every character that is not a
letter or digit replaced by `_`. It contains the physical port chain, so it
identifies a device on a port, is unique per device, and survives an ini file
(raw paths contain `#`, which ini parsers treat as a comment). Save the path in
your settings, not the index: Windows does not keep the enumeration order
stable. The rule is fixed because saved assignments depend on it. Name and path
pointers stay valid until `RawInput_Shutdown` or the next `RawInput_Initialize`.

Devices present at initialization are registered immediately; a device that
shows up later is registered on its first input. Remote-desktop virtual devices
(`RDP_MOU`, `RDP_KBD`) are skipped. A device whose information Windows will not
give (a made-up handle, as the tests use) still registers, with the name
`UNKNOWN DEVICE` and an empty path.

## Threading

* **Default: worker thread.** `RawInput_ProcessInput` copies the record into a
  queue (one lock, no allocation in steady state) and returns; a worker thread
  updates the state and runs the callbacks. Callbacks therefore run on the
  worker thread.
* **Synchronous:** `RawInput_SetSynchronous(true)` before `RawInput_Initialize`.
  No worker thread; the state is updated, and callbacks run, on the thread that
  called `RawInput_ProcessInput` or `RawInput_Inject`. Lowest latency.
* Callbacks are called with no library lock held, so they may call any function
  here except `RawInput_Initialize` / `RawInput_Shutdown` (ignored from a
  callback). The log callback must not call those either.
* Reading takes no lock. Motion values are atomics (the writer adds, a reader
  takes the value and zeroes it in one step), so no movement is lost, however
  fast the mouse reports. `key[]`, `mouse_b` and the hold counters are plain
  values written under a lock and read without one, as before.
* The mode is fixed when `RawInput_Initialize` runs.
* Do not call `RawInput_Initialize` or `RawInput_Shutdown` while another thread
  is feeding input.
* The library state is allocated once and never freed, and `RawInput_Shutdown`
  is registered with `atexit` on the first `RawInput_Initialize`, so a program
  that never calls it still exits cleanly. A program that links the library
  into a DLL should call `RawInput_Shutdown` itself before the DLL unloads.
* `RawInput_Shutdown` is safe to call any number of times, with or without a
  session. It stops the worker thread, discards queued records, and
  unregisters the keyboard and mouse usages.

## Pause

`RawInput_SetPaused(true)` is for focus loss: it clears `key[]`, the hold
counters, `mouse_b`, the per-device keys and buttons and all pending motion,
discards queued records, and makes `RawInput_ProcessInput` and
`RawInput_Inject` discard input until `RawInput_SetPaused(false)`. The pause
flag is checked again, under the state lock, before a record changes anything:
a record that was already queued when the pause began cannot set a key
afterwards. The accumulated position (`GetMouseX`...) is not input state and is
kept. Pausing twice, or resuming when not paused, is a no-op.

## Device names and usb.ids

The display name of a device is the first of: the description of a non-generic
driver (registry `DeviceDesc`, walking the USB tree when the HID node has none),
the HID product string, the bus-reported name, the `usb.ids` product, the
`usb.ids` vendor plus the product id, a generic description, and finally a short
`HID#VID_xxxx&PID_xxxx` form. Names are reduced to ASCII and at most 63
characters. `usb.ids` (the public USB id list) is optional:
`RawInput_SetUsbIdsPath("C:\\...\\usb.ids")` (UTF-8, before
`RawInput_Initialize`). It is read lazily, the first time a device needs it,
at most 4 MB. With no path set it is skipped.

## Logging

`RawInput_SetLogCallback(fn)` receives one-line messages (initialization,
device registration, usb.ids). The default is silent; there is no dependency on
a logging library. The callback can be called from any thread.

## Legacy key names

Unless `RAWINPUT_NO_LEGACY_KEY_NAMES` is defined before including
`rawinput.h`, the classic names (`KEY_A`, `KEY_ESC`, `KEY_LEFT`, `KEY_SPACE`,
...) are defined as the matching `AAEKEY_*` enumerators. `sys_input.h` itself
has only the `AAEKEY_*` names, because `KEY_*` collides with Linux's
`input-event-codes.h`. All legacy names have the same value as in the classic
2025 header; no name differs. Nine pairs of names share a value (for example
`KEY_TILDE` / `KEY_BACKQUOTE`, `KEY_ALT` / `KEY_LMENU`), as they always did;
the full list is in `sys_input.h`.

`bset`, `bclr`, `toUpper` and `RI_MOUSE_HWHEEL` are no longer defined. (The
Windows SDK defines `RI_MOUSE_HWHEEL` itself.)

## Changes versus AAE's previous copy

* The wheel delta is signed (scrolling down used to add 65416 instead of -120);
  the absolute wheel advances too.
* Merged and per-device motion are atomics; nothing is lost between a record
  and a read.
* One state mutex replaces the mice/keyboard mutexes; the pause flag is checked
  under it; callbacks run after it is released.
* Every key index is masked to 0..255, including `isKeyHeld` and the key
  callback's key.
* `GetRawInputData` is checked and a failed record dropped.
* Device paths are queried at the size Windows reports, not into fixed buffers
  (names longer than 255 characters used to fail). The ANSI API and the
  sanitizing rule are unchanged, so saved assignments still match.
* A new device's name and path are resolved without holding the state mutex.
* Windows' fake Shift (E0-prefixed make code 0x2A or 0x36 around cursor keys)
  is dropped.
* `GetModifierFlags` is called only when a callback needs it.
* State is one struct allocated once; `atexit` shutdown; `RawInput_Shutdown` is
  idempotent and unregisters the usages (it did not before).
* `usb.ids` comes from `RawInput_SetUsbIdsPath`; the old copy looked for the
  file next to the program through a project helper, so a program that wants
  that must now pass the path.
* Logging goes through `RawInput_SetLogCallback`.
* New: `RawInput_SetSynchronous`, `RawInput_Inject`, `RawInput_Drain`.
* Removed: `rawinput_win32.h` (its three functions are in `rawinput.h`),
  `getWindowSize` (never declared), the `_WIN32_WINNT` redefinition, the
  `windowHandle`, `lastkey` and `m_mouseStateRaw` globals, `bset`/`bclr`/
  `toUpper`. The only non-static globals are `key[256]` and `mouse_b`.

## Limits

* At most 8 mice and 8 keyboards (`RI_MAX_MICE`, `RI_MAX_KBDS`); further devices
  still feed the merged state.
* No hot-unplug handling: a registered device stays in the table.
* No gamepads or other HID devices, no key remapping.
* Windows only; `sys_input.h` alone is portable.
* Absolute-position pointing devices are treated like relative ones (their
  coordinates are accumulated as deltas), as before.

## Tests

```
tests\build_and_run.bat [c++17|c++20]
```

Builds `test_device_names.exe` and `rawinput_tests.exe` with MSVC (`/W4`) into
`tests\build` and runs both; the exit code is non-zero if either fails. No
devices are needed: the tests create a message-only window and feed hand-built
`RAWINPUT` records through `RawInput_Inject`, using a null `hDevice` for the
merged stream and made-up handles for single devices. The machine's real
devices are enumerated too, so the tables must have room for three more of each
kind. They cover keys (down, up, held, the E0/E1 fix-up table, VKey 255, fake
Shift, out-of-range codes), the mouse (signed wheel, deltas and scale,
buttons), per-device separation and full tables, the callbacks (arguments,
thread per mode, re-entrant calls), pause (including 200 rounds against a
concurrent injector), a million records from a reader that resets constantly,
re-initialization, shutdown twice and without initialization, exit without
shutdown (a child process), the log callback, the `usb.ids` path, the legacy
`KEY_*` values, and the saved-path identity rule against the machine's real
devices. They print the cost per record in both modes.

## Vendoring rule

Programs keep byte-identical copies of `rawinput.h`, `rawinput.cpp`,
`sys_input.h`, `device_names.h` and `device_names.cpp` and update them from
this folder. A fix is made here first, then copied out. Do not edit a vendored
copy.
