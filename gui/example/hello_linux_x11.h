// SPDX-License-Identifier: MIT
// hello_linux_x11.h - the X11 window operations of the scripted checks. The
// window module has no minimize or restore request, so the example asks the X
// server itself, on the Display and Window the module exposes through
// LinuxWindow_X11Display() / LinuxWindow_X11Window() (the way the vk_core smoke
// test does). Kept in its own file because Xlib's macros (None, Bool, Status,
// True, False) must not reach the rest of the program.
#pragma once

namespace hello_linux_x11
{
    // Sends the ICCCM WM_CHANGE_STATE request. False when it could not be sent;
    // whether the window manager honours it is another question (the window
    // reports minimized when it does).
    bool Iconify(void* display, unsigned long window);

    // Maps the window again and asks an EWMH manager to activate it.
    bool Restore(void* display, unsigned long window);
}
