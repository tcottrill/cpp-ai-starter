// display_refresh_linux.cpp -- Linux implementation of display_refresh.h.
//
// The argument is ignored: there is one window, and the active backend knows
// which monitor it is on (X11: XRandR, the monitor holding the window's center).
// 0 means unknown, which differs from the Win32 side's 60: a caller that wants a
// default makes its own.
#include "display_refresh.h"

#include "linux_private.h"

double Display_QueryRefreshHz(void* /*nativeWindow*/)
{
	return LinuxWindow_RefreshHz();
}
