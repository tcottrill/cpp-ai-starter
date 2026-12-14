// SPDX-License-Identifier: MIT
// hello_linux_x11.cpp - see hello_linux_x11.h. The calls are those of the
// vk_core smoke test's smoke_x11.cpp.
#include "hello_linux_x11.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

namespace hello_linux_x11
{
    bool Iconify(void* display, unsigned long window)
    {
        Display* dpy = static_cast<Display*>(display);
        if (!dpy || !window)
            return false;
        const Status ok = XIconifyWindow(dpy, static_cast<Window>(window), DefaultScreen(dpy));
        XFlush(dpy);
        return ok != 0;
    }

    bool Restore(void* display, unsigned long window)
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
}
