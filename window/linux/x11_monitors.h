#pragma once
// ===========================================================================
// x11_monitors.h - monitors, placement helpers, size hints and the window icon
// for the X11 window (the code that does not belong in x11_window.cpp).
//
// NO Xlib IN THIS HEADER (see x11_window.h): the display is the forward-declared
// _XDisplay, a window is an unsigned long. SortMonitors, PickMonitor and
// X11_MonitorAt are pure and need no display; the unit test
// tests/linux_monitor_order_test.cpp links only those.
// ===========================================================================
#include <cstdint>
#include <string>
#include <vector>

#include "sys_window.h"

struct _XDisplay;
struct X11Libs;

struct LinuxMonitor {
	SysRect rect;            // the monitor on the X screen
	SysRect work;            // rect intersected with _NET_WORKAREA (== rect with no work area)
	std::string id;          // XRandR output name, plus ":" and the EDID serial (hex) when EDID exists
	bool   primary = false;
	double refreshHz = 0.0;  // 0 = unknown
};

// _NET_WORKAREA of the default screen (desktop 0): the screen minus panels.
// false where the window manager does not set it (gamescope, bare WSLg).
bool X11_ReadWorkArea(_XDisplay* dpy, SysRect* out);

// XRandR monitors, sorted (SortMonitors). Never empty: without XRandR (or on a
// failure) it is one monitor, the whole screen, primary, id empty, refresh 0.
std::vector<LinuxMonitor> X11_ListMonitors(_XDisplay* dpy, const X11Libs& libs);

// Primary first, then by rect.left, then rect.top.
void SortMonitors(std::vector<LinuxMonitor>& monitors);

// The index for WindowConfig::startingMonitor (1-based number) and
// startingMonitorId on a SORTED list: the id wins when a monitor has it; an
// out-of-range number gives 0.
int PickMonitor(const std::vector<LinuxMonitor>& monitors, int number, const std::string& id);

// The monitor holding the point, else the nearest one by distance to its rect;
// -1 only for an empty list.
int X11_MonitorAt(const std::vector<LinuxMonitor>& monitors, int x, int y);

// WM_NORMAL_HINTS for a window of client size w x h at x, y (the frame position
// requested): PPosition|PSize, PMinSize from minClient*, min == max when the
// window is not resizable (unless fullscreen: some window managers refuse to
// fullscreen a fixed-size window, so only the minimum is kept then), PAspect
// when lockAspect.
void X11_ApplyNormalHints(_XDisplay* dpy, unsigned long window, const WindowConfig& config,
                          int x, int y, int w, int h, bool fullscreen);

// _NET_WM_BYPASS_COMPOSITOR: 1 asks the compositor to step aside, 0 means no preference.
void X11_SetBypassCompositor(_XDisplay* dpy, unsigned long window, bool bypass);

// _NET_WM_ICON from premultiplied-or-not ARGB pixels (top row first); nullptr or
// a non-positive size removes the property.
void X11_SetWindowIcon(_XDisplay* dpy, unsigned long window, const uint32_t* argb, int w, int h);

// Refresh rate in Hz of the monitor holding the window's center; 0 when unknown.
double X11_WindowRefreshHz(_XDisplay* dpy, unsigned long window);
