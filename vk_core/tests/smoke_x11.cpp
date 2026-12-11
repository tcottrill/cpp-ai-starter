// SPDX-License-Identifier: MIT
// smoke_x11.cpp - the smoke test's X11 window operations (Linux only): the
// window module has no minimize or restore request, so the test asks the X
// server itself, on the Display and Window the module exposes through
// LinuxWindow_X11Display() / LinuxWindow_X11Window(). Kept in its own file
// because Xlib's macros (None, Bool, Status, True, False) must not reach the
// rest of the test. The module itself makes no X call for any of this.
#include "smoke_x11.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

namespace smoke {

bool X11Iconify(void* display, unsigned long window)
{
    Display* dpy = static_cast<Display*>(display);
    if (!dpy || !window)
        return false;
    // XIconifyWindow sends the ICCCM WM_CHANGE_STATE request to the window
    // manager; whether it is honoured is the window manager's choice and is
    // checked separately (X11IsIconic).
    const Status ok = XIconifyWindow(dpy, static_cast<Window>(window), DefaultScreen(dpy));
    XFlush(dpy);
    return ok != 0;
}

bool X11Restore(void* display, unsigned long window)
{
    Display* dpy = static_cast<Display*>(display);
    if (!dpy || !window)
        return false;
    const Window win = static_cast<Window>(window);
    // ICCCM: mapping an iconic window asks the window manager to restore it.
    // _NET_ACTIVE_WINDOW (source 2, a pager) also asks EWMH managers to
    // de-iconify and focus it; managers without EWMH ignore the message.
    XMapRaised(dpy, win);
    XEvent ev{};
    ev.xclient.type = ClientMessage;
    ev.xclient.window = win;
    ev.xclient.message_type = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", False);
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = 2;
    ev.xclient.data.l[1] = CurrentTime;
    XSendEvent(dpy, DefaultRootWindow(dpy), False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XFlush(dpy);
    return true;
}

bool X11IsIconic(void* display, unsigned long window)
{
    Display* dpy = static_cast<Display*>(display);
    if (!dpy || !window)
        return false;
    // WM_STATE is written by the window manager: IconicState is its word
    // that the window is iconified (an unmapped window alone could also be
    // withdrawn).
    const Atom wmState = XInternAtom(dpy, "WM_STATE", True);
    if (wmState == None)
        return false;
    Atom type = None;
    int format = 0;
    unsigned long n = 0, after = 0;
    unsigned char* data = nullptr;
    bool iconic = false;
    if (XGetWindowProperty(dpy, static_cast<Window>(window), wmState, 0, 2, False, wmState, &type, &format,
                           &n, &after, &data) == Success && data) {
        if (format == 32 && n >= 1)
            iconic = reinterpret_cast<long*>(data)[0] == IconicState;
        XFree(data);
    }
    return iconic;
}

} // namespace smoke
