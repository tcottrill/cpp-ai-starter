# monitor_select

Stable multi-monitor selection for Win32 C++ programs. Two files
(`monitor_select.h`, `monitor_select.cpp`), plain C++17, links `user32.lib`
only, compiles with `_WIN32_WINNT=0x0601` (Windows 7) and up.

## The problem

`EnumDisplayMonitors` order is not stable. Toggling NVIDIA G-Sync, updating
a driver, or hot-plugging a display re-enumerates the monitors, so "monitor 1
= first in enumeration order" suddenly means the secondary display. A program
that stores `starting_monitor=1` then opens on the wrong screen.

## Numbering rule

* `1` = the OS primary monitor (`MONITORINFOF_PRIMARY`).
* `2..N` = the remaining monitors sorted by `rcMonitor.left`, then `.top`.

This depends only on the physical layout (Windows display arrangement), so it
is stable across driver re-enumeration as long as the layout is unchanged.

For users who want an unambiguous pin, each monitor also carries a `deviceId`:
the `monitorDevicePath` from `DisplayConfigGetDeviceInfo`
(`DISPLAYCONFIG_TARGET_DEVICE_NAME`). It combines the monitor's EDID model
(e.g. `GSM5AB8`) with a PnP instance (`UID...`) tied to the GPU output it is
plugged into, so it survives re-enumeration, G-Sync toggles, reboots and
layout changes. Moving the cable to a different GPU port or a new GPU changes
it; `Select()` then falls back to the number, so nothing breaks.

## Why `\\.\DISPLAYn` is not an id

The GDI name is assigned by the OS in enumeration order and renumbers for the
same reasons the enumeration order changes. `gdiName` is reported for
information only; never persist it or select by it.

## API (namespace `monsel`)

```cpp
struct MonitorDesc { int number; HMONITOR handle; RECT monitorRect, workRect;
                     bool primary; std::string gdiName, friendlyName, deviceId; };

std::vector<MonitorDesc> Enumerate();     // sorted by number, never empty
MonitorDesc Primary();
MonitorDesc FromWindow(HWND);             // nearest monitor, fully populated
MonitorDesc Select(int number, const std::string& deviceId, std::string* reason = nullptr);
bool        IsRectVisible(const RECT&);
RECT        CenterInWorkArea(int width, int height, const MonitorDesc&);
std::string DescribeAll();                // one line per monitor, for logs
```

`Select` resolution order: `deviceId` (case-insensitive) if non-empty and
connected, else `number` if in range, else the primary. It never fails.
`reason` receives a one-line explanation such as `matched device id`,
`device id not connected, using number 2`, or
`number 3 out of range (2 monitors), using primary`.

All strings are UTF-8. The module does no logging; callers log what it returns.
If `QueryDisplayConfig` fails, `deviceId`/`friendlyName` are simply empty.

## Integrating into a program

1. INI keys: `starting_monitor` (int, default 1) and `starting_monitor_id`
   (string, default empty). The user copies the id from the startup log.
2. At startup call `monsel::Select(startingMonitor, startingMonitorId, &reason)`
   and log the reason plus `monsel::DescribeAll()`.
3. Validate any restored window rect with `monsel::IsRectVisible`; if it is not
   visible, use `monsel::CenterInWorkArea(w, h, selected)` on the selected
   monitor.
4. Handle `WM_DISPLAYCHANGE`: if borderless fullscreen, re-fit the window to
   `monsel::FromWindow(hwnd).monitorRect`; if windowed and the window rect is
   no longer visible, move it with `CenterInWorkArea` on `monsel::Primary()`.

## Vendoring

Programs vendor a copy of `monitor_select.h` and `monitor_select.cpp` (with a
one-line "Vendored copy" comment at the top) and must keep it in sync with this
master copy in `shared\monitor_select`.

## Test

`test\build.bat` builds `test\monsel_list.exe`:

```
monsel_list.exe [number] [deviceId]
```

It prints every monitor, then the `Select` result and reason.
