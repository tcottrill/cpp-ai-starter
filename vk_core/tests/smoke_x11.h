// SPDX-License-Identifier: MIT
// smoke_x11.h - X11 window operations for the smoke test (Linux, X11 backend
// only); see smoke_x11.cpp. No Xlib header here: the handles are the ones
// LinuxWindow_X11Display() and LinuxWindow_X11Window() return.
#pragma once

namespace smoke {

bool X11Iconify(void* display, unsigned long window);    // false: the request could not be sent
bool X11Restore(void* display, unsigned long window);
bool X11IsIconic(void* display, unsigned long window);   // the window manager's WM_STATE says IconicState

} // namespace smoke
