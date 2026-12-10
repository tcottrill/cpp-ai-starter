// ===========================================================================
// linux_system_settings.cpp - see linux_system_settings.h.
// ===========================================================================
#include "linux_system_settings.h"

#include <X11/Xlib.h>

#include "linux_log.h"
#include "linux_private.h"
#include "x11_libs.h"

namespace {
bool s_keepAwakeOn = false;       // what the server has been told by this process
bool s_loggedNoScreenSaver = false;
int  s_keepAwakeLogCount = 0;     // caps the per-change logging
}

void LinuxSystem_SetKeepAwake(_XDisplay* dpy, unsigned long window, bool keepAwake)
{
	(void)window;   // the suspend belongs to the connection, not to a window
	if (!dpy || keepAwake == s_keepAwakeOn)
		return;

	const X11Libs& libs = X11Libs_Get(dpy);
	if (!libs.xss) {
		// The WSLg server has no screensaver extension: this is the path it takes.
		if (!s_loggedNoScreenSaver) {
			s_loggedNoScreenSaver = true;
			WLOG_INFO("LinuxWindow: keep-awake asked for but XScreenSaver is not available; "
			          "the screensaver is not suspended");
		}
		return;
	}

	libs.XScreenSaverSuspend(dpy, keepAwake ? True : False);
	XFlush(dpy);
	s_keepAwakeOn = keepAwake;
	if (s_keepAwakeLogCount < 4) {
		++s_keepAwakeLogCount;
		WLOG_INFO("LinuxWindow: screensaver %s", keepAwake ? "suspended" : "allowed again");
	}
}

// Best effort, for a crash handler. A signal handler cannot safely use the live
// Xlib connection, and this function is NOT async-signal-safe either (it opens a
// fresh connection and allocates) - usually good enough. The server already drops
// the pointer grab and the XFixes hide when the process dies; only the root
// cursor outlives it, so that is what is handed back.
void Linux_EmergencyRestore()
{
	Display* dpy = XOpenDisplay(nullptr);
	if (!dpy)
		return;
	XUndefineCursor(dpy, DefaultRootWindow(dpy));
	XFlush(dpy);
	XCloseDisplay(dpy);
}
