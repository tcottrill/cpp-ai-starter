#pragma once
// ===========================================================================
// win32_dpi.h - DPI awareness, per-monitor DPI, frame metrics and the
// Windows 11 window-frame tweaks. Requires Windows 10 1703 or later.
// ===========================================================================
#include "win32_private.h"
#include "window_layout.h"

// Makes the process Per-Monitor V2 DPI aware. Call before creating any
// window. Safe to call more than once.
void Win32_EnableDpiAwareness();

// 1.0 = 100% scaling, 1.5 = 150%. 1.0 for a null window or a process that is
// not DPI aware.
float Win32_DpiScaleForWindow(HWND hwnd);

// DPI (96 = 100%) of the monitor holding the center of the given screen rect.
// Use it to size a frame BEFORE the window exists. 96 on failure, and always
// 96 when the process is not DPI aware.
UINT Win32_DpiForMonitorRect(const RECT& screenRect);

// What the non-client frame adds around a client area for these styles at this
// DPI. Frame metrics scale with the monitor's DPI, so the plain
// AdjustWindowRect (system DPI only) gives the wrong client size on a monitor
// whose scaling differs from the primary's.
winlayout::FrameSize Win32_FrameSizeForDpi(DWORD style, DWORD exStyle, UINT dpi);

// How far the window rect extends past the frame the user sees (the invisible
// resize border). Measured, not assumed: GetWindowRect against DWM's extended
// frame bounds. All zero for a hidden window or if DWM cannot say.
winlayout::FrameInset Win32_QueryFrameInset(HWND hwnd);

// Windows 11 only; harmless no-ops on Windows 10.
void Win32_DisableRoundedCorners(HWND hwnd);
void Win32_DisableNCRendering(HWND hwnd);
