// ===========================================================================
// x11_libs.cpp - see x11_libs.h.
//
// Ported from AAE's linux_window.cpp (the XFixes and XTEST dlopen blocks):
// soft dependency throughout, a missing library, a missing symbol or a server
// without the extension all just leave the group's flag false.
// ===========================================================================
#include "x11_libs.h"

#include <dlfcn.h>

#include <cstdlib>
#include <cstring>

#include "linux_log.h"

namespace {

// True when name is in the comma separated list in SHARED_WINDOW_NO_DLOPEN.
bool Disabled(const char* name, const char* alias = nullptr)
{
	const char* list = std::getenv("SHARED_WINDOW_NO_DLOPEN");
	if (!list || !*list)
		return false;
	const size_t a = std::strlen(name);
	const size_t b = alias ? std::strlen(alias) : 0;
	for (const char* p = list; *p;) {
		const char* end = std::strchr(p, ',');
		const size_t n = end ? static_cast<size_t>(end - p) : std::strlen(p);
		if ((n == a && std::strncmp(p, name, n) == 0) || (alias && n == b && std::strncmp(p, alias, n) == 0))
			return true;
		if (!end)
			break;
		p = end + 1;
	}
	return false;
}

// The versioned SONAME every runtime package ships; the unversioned name is a
// -dev symlink, tried second so a machine with only the SDK still works.
void* Open(const char* soname, const char* plain)
{
	void* lib = dlopen(soname, RTLD_LAZY | RTLD_LOCAL);
	if (!lib)
		lib = dlopen(plain, RTLD_LAZY | RTLD_LOCAL);
	return lib;
}

template <class Fn>
void Sym(void* lib, Fn& out, const char* name)
{
	*reinterpret_cast<void**>(&out) = dlsym(lib, name);
}

// Why a group is unavailable, for the log line.
void NotAvailable(const char* group, const char* why)
{
	WLOG_INFO("X11Libs: %s not available (%s)", group, why);
}

// XFixes brings up display-level cursor hiding. This is what actually hides the
// pointer under gamescope. A window cursor attribute is advice about OUR window;
// gamescope composites its own pointer overlay and had gone on drawing an arrow
// over a window that was created blank, with a blank grab cursor, and with the
// grab held. XFixesHideCursor is a DISPLAY-level request, which is the level
// the thing drawing the arrow operates at.
//
// dlopen'd because the runtime library is present everywhere that matters but
// the -dev package often is not, and this must not become a hard build
// dependency for a fallback path. Same approach the Vulkan loader uses.
void LoadXFixes(Display* dpy, X11Libs& l)
{
	if (Disabled("xfixes")) { NotAvailable("XFixes", "switched off by SHARED_WINDOW_NO_DLOPEN"); return; }
	void* lib = Open("libXfixes.so.3", "libXfixes.so");
	if (!lib) { NotAvailable("XFixes", "libXfixes.so.3 not found"); return; }
	Sym(lib, l.XFixesQueryExtension, "XFixesQueryExtension");
	Sym(lib, l.XFixesQueryVersion, "XFixesQueryVersion");
	Sym(lib, l.XFixesHideCursor, "XFixesHideCursor");
	Sym(lib, l.XFixesShowCursor, "XFixesShowCursor");
	if (!l.XFixesQueryExtension || !l.XFixesQueryVersion || !l.XFixesHideCursor || !l.XFixesShowCursor) {
		NotAvailable("XFixes", "library present but a symbol is missing");
		return;
	}
	int ev = 0, er = 0;
	if (!l.XFixesQueryExtension(dpy, &ev, &er)) { NotAvailable("XFixes", "the server has no XFIXES extension"); return; }
	// QueryVersion is not optional: it is what negotiates the version with the
	// server, and HideCursor needs XFixes 4 or later.
	l.XFixesQueryVersion(dpy, &l.xfixesMajor, &l.xfixesMinor);
	if (l.xfixesMajor < 4) {
		NotAvailable("XFixes", "version too old for HideCursor, need 4");
		return;
	}
	l.xfixes = true;
	WLOG_INFO("X11Libs: XFixes %d.%d available - display-level cursor hiding", l.xfixesMajor, l.xfixesMinor);
}

// XTEST: the "wiggle the mouse for them" fallback. XWarpPointer is not enough
// under XWayland - Wayland gives ordinary clients no way to move the pointer, so
// a warp is close to a no-op there. XTEST injects motion through the server's
// input path, the same road real device input travels.
void LoadXTest(Display* dpy, X11Libs& l)
{
	if (Disabled("xtst", "xtest")) { NotAvailable("XTEST", "switched off by SHARED_WINDOW_NO_DLOPEN"); return; }
	void* lib = Open("libXtst.so.6", "libXtst.so");
	if (!lib) { NotAvailable("XTEST", "libXtst.so.6 not found"); return; }
	Sym(lib, l.XTestQueryExtension, "XTestQueryExtension");
	Sym(lib, l.XTestFakeRelativeMotionEvent, "XTestFakeRelativeMotionEvent");
	if (!l.XTestQueryExtension || !l.XTestFakeRelativeMotionEvent) {
		NotAvailable("XTEST", "library present but a symbol is missing");
		return;
	}
	int ev = 0, er = 0, maj = 0, min = 0;
	if (!l.XTestQueryExtension(dpy, &ev, &er, &maj, &min)) { NotAvailable("XTEST", "the server has no XTEST extension"); return; }
	l.xtest = true;
	WLOG_INFO("X11Libs: XTEST %d.%d available - pointer nudge", maj, min);
}

void LoadXScreenSaver(Display* dpy, X11Libs& l)
{
	if (Disabled("xss")) { NotAvailable("XScreenSaver", "switched off by SHARED_WINDOW_NO_DLOPEN"); return; }
	void* lib = Open("libXss.so.1", "libXss.so");
	if (!lib) { NotAvailable("XScreenSaver", "libXss.so.1 not found"); return; }
	Sym(lib, l.XScreenSaverQueryExtension, "XScreenSaverQueryExtension");
	Sym(lib, l.XScreenSaverSuspend, "XScreenSaverSuspend");
	if (!l.XScreenSaverQueryExtension || !l.XScreenSaverSuspend) {
		NotAvailable("XScreenSaver", "library present but a symbol is missing");
		return;
	}
	int ev = 0, er = 0;
	if (!l.XScreenSaverQueryExtension(dpy, &ev, &er)) { NotAvailable("XScreenSaver", "the server has no MIT-SCREEN-SAVER extension"); return; }
	l.xss = true;
	WLOG_INFO("X11Libs: XScreenSaver available - keep-awake");
}

// Xcursor needs no server extension: it builds ARGB cursors through the core
// protocol and RENDER, which Xlib reports itself when the load is attempted.
void LoadXcursor(X11Libs& l)
{
	if (Disabled("xcursor")) { NotAvailable("Xcursor", "switched off by SHARED_WINDOW_NO_DLOPEN"); return; }
	void* lib = Open("libXcursor.so.1", "libXcursor.so");
	if (!lib) { NotAvailable("Xcursor", "libXcursor.so.1 not found"); return; }
	Sym(lib, l.XcursorImageCreate, "XcursorImageCreate");
	Sym(lib, l.XcursorImageDestroy, "XcursorImageDestroy");
	Sym(lib, l.XcursorImageLoadCursor, "XcursorImageLoadCursor");
	Sym(lib, l.XcursorLibraryLoadCursor, "XcursorLibraryLoadCursor");
	if (!l.XcursorImageCreate || !l.XcursorImageDestroy || !l.XcursorImageLoadCursor) {
		NotAvailable("Xcursor", "library present but a symbol is missing");
		return;
	}
	l.xcursor = true;
	WLOG_INFO("X11Libs: Xcursor available - ARGB cursor images");
}

void LoadXRandR(Display* dpy, X11Libs& l)
{
	if (Disabled("xrandr")) { NotAvailable("XRandR", "switched off by SHARED_WINDOW_NO_DLOPEN"); return; }
	void* lib = Open("libXrandr.so.2", "libXrandr.so");
	if (!lib) { NotAvailable("XRandR", "libXrandr.so.2 not found"); return; }
	Sym(lib, l.XRRQueryExtension, "XRRQueryExtension");
	Sym(lib, l.XRRQueryVersion, "XRRQueryVersion");
	Sym(lib, l.XRRGetScreenResourcesCurrent, "XRRGetScreenResourcesCurrent");
	Sym(lib, l.XRRFreeScreenResources, "XRRFreeScreenResources");
	Sym(lib, l.XRRGetOutputInfo, "XRRGetOutputInfo");
	Sym(lib, l.XRRFreeOutputInfo, "XRRFreeOutputInfo");
	Sym(lib, l.XRRGetCrtcInfo, "XRRGetCrtcInfo");
	Sym(lib, l.XRRFreeCrtcInfo, "XRRFreeCrtcInfo");
	Sym(lib, l.XRRGetOutputPrimary, "XRRGetOutputPrimary");
	Sym(lib, l.XRRGetOutputProperty, "XRRGetOutputProperty");
	if (!l.XRRQueryExtension || !l.XRRQueryVersion || !l.XRRGetScreenResourcesCurrent || !l.XRRFreeScreenResources ||
	    !l.XRRGetOutputInfo || !l.XRRFreeOutputInfo || !l.XRRGetCrtcInfo || !l.XRRFreeCrtcInfo ||
	    !l.XRRGetOutputPrimary || !l.XRRGetOutputProperty) {
		NotAvailable("XRandR", "library present but a symbol is missing");
		return;
	}
	int ev = 0, er = 0;
	if (!l.XRRQueryExtension(dpy, &ev, &er)) { NotAvailable("XRandR", "the server has no RANDR extension"); return; }
	l.XRRQueryVersion(dpy, &l.xrandrMajor, &l.xrandrMinor);
	if (l.xrandrMajor < 1 || (l.xrandrMajor == 1 && l.xrandrMinor < 2)) {
		NotAvailable("XRandR", "version too old for monitors, need 1.2");
		return;
	}
	l.xrandrLib = lib;
	l.xrandr = true;
	WLOG_INFO("X11Libs: XRandR %d.%d available - monitors", l.xrandrMajor, l.xrandrMinor);
}

void LoadXInput2(Display* dpy, X11Libs& l)
{
	if (Disabled("xi", "xi2")) { NotAvailable("XInput2", "switched off by SHARED_WINDOW_NO_DLOPEN"); return; }
	void* lib = Open("libXi.so.6", "libXi.so");
	if (!lib) { NotAvailable("XInput2", "libXi.so.6 not found"); return; }
	Sym(lib, l.XIQueryVersion, "XIQueryVersion");
	Sym(lib, l.XISelectEvents, "XISelectEvents");
	if (!l.XIQueryVersion || !l.XISelectEvents) { NotAvailable("XInput2", "library present but a symbol is missing"); return; }
	int ev = 0, er = 0;
	if (!XQueryExtension(dpy, "XInputExtension", &l.xi2Opcode, &ev, &er)) {
		NotAvailable("XInput2", "the server has no XInputExtension");
		return;
	}
	// Ask for 2.0; the server answers with what it has.
	l.xi2Major = 2;
	l.xi2Minor = 0;
	if (l.XIQueryVersion(dpy, &l.xi2Major, &l.xi2Minor) != Success || l.xi2Major < 2) {
		NotAvailable("XInput2", "the server does not speak XInput 2");
		return;
	}
	l.xi2Lib = lib;
	l.xi2 = true;
	WLOG_INFO("X11Libs: XInput2 %d.%d available - raw motion", l.xi2Major, l.xi2Minor);
}

} // namespace

const X11Libs& X11Libs_Get(Display* dpy)
{
	static X11Libs s_libs;
	static bool s_loaded = false;
	if (s_loaded || !dpy)
		return s_libs;
	s_loaded = true;

	LoadXFixes(dpy, s_libs);
	LoadXTest(dpy, s_libs);
	LoadXRandR(dpy, s_libs);
	LoadXInput2(dpy, s_libs);
	LoadXcursor(s_libs);
	LoadXScreenSaver(dpy, s_libs);
	return s_libs;
}
