#pragma once
// ===========================================================================
// x11_libs.h - the X extension libraries, loaded at run time.
//
// XFixes, XTEST, XRandR, XInput2, Xcursor and XScreenSaver are opened with
// dlopen, never linked and never included: the runtime libraries are present
// everywhere that matters but the -dev packages often are not, and none of
// these may become a hard build dependency for a fallback path. The few
// function types needed are declared here, by hand.
//
// Each group is independently optional: a missing library, a missing symbol
// or a server without the extension leaves just that group's flag false.
// ===========================================================================
#include <X11/Xlib.h>

struct X11Libs {
	// One flag per group: library loaded, symbols resolved, server has the
	// extension (at the version the group needs).
	bool xfixes = false;   // libXfixes.so.3: display-level cursor hide (needs 4.0)
	bool xtest  = false;   // libXtst.so.6:   fake pointer motion
	bool xrandr = false;   // libXrandr.so.2: monitors
	bool xi2    = false;   // libXi.so.6:     raw motion (needs 2.0)
	bool xcursor = false;  // libXcursor.so.1: ARGB cursor images
	bool xss    = false;   // libXss.so.1:    screensaver suspend

	// XFixes
	int  (*XFixesQueryExtension)(Display*, int* eventBase, int* errorBase) = nullptr;
	int  (*XFixesQueryVersion)(Display*, int* major, int* minor) = nullptr;
	void (*XFixesHideCursor)(Display*, Window) = nullptr;
	void (*XFixesShowCursor)(Display*, Window) = nullptr;
	int  xfixesMajor = 0, xfixesMinor = 0;

	// XTEST
	int (*XTestQueryExtension)(Display*, int* eventBase, int* errorBase, int* major, int* minor) = nullptr;
	int (*XTestFakeRelativeMotionEvent)(Display*, int dx, int dy, unsigned long delay) = nullptr;

	// XScreenSaver
	int  (*XScreenSaverQueryExtension)(Display*, int* eventBase, int* errorBase) = nullptr;
	void (*XScreenSaverSuspend)(Display*, int suspend) = nullptr;

	// Xcursor. XcursorImage* is opaque here; a later task describes its layout.
	void* (*XcursorImageCreate)(int width, int height) = nullptr;
	void  (*XcursorImageDestroy)(void* image) = nullptr;
	Cursor (*XcursorImageLoadCursor)(Display*, const void* image) = nullptr;
	Cursor (*XcursorLibraryLoadCursor)(Display*, const char* name) = nullptr;   // may be missing: not part of `xcursor`

	// XRandR: the library handle, the version query and the monitor functions.
	// The result structs (XRRScreenResources, XRROutputInfo, XRRCrtcInfo) are
	// opaque here; x11_monitors.cpp declares the layouts it reads. RROutput and
	// RRCrtc are XIDs (unsigned long). The group is on only when every one of
	// these resolved.
	void* xrandrLib = nullptr;
	int (*XRRQueryExtension)(Display*, int* eventBase, int* errorBase) = nullptr;
	int (*XRRQueryVersion)(Display*, int* major, int* minor) = nullptr;
	void* (*XRRGetScreenResourcesCurrent)(Display*, Window) = nullptr;
	void  (*XRRFreeScreenResources)(void* resources) = nullptr;
	void* (*XRRGetOutputInfo)(Display*, void* resources, unsigned long output) = nullptr;
	void  (*XRRFreeOutputInfo)(void* outputInfo) = nullptr;
	void* (*XRRGetCrtcInfo)(Display*, void* resources, unsigned long crtc) = nullptr;
	void  (*XRRFreeCrtcInfo)(void* crtcInfo) = nullptr;
	unsigned long (*XRRGetOutputPrimary)(Display*, Window) = nullptr;
	int   (*XRRGetOutputProperty)(Display*, unsigned long output, Atom property, long offset, long length,
	                              int deleteIt, int pending, Atom reqType, Atom* actualType, int* actualFormat,
	                              unsigned long* nitems, unsigned long* bytesAfter, unsigned char** prop) = nullptr;
	int xrandrMajor = 0, xrandrMinor = 0;

	// XInput2: the library handle and the version query.
	void* xi2Lib = nullptr;
	int (*XIQueryVersion)(Display*, int* major, int* minor) = nullptr;
	// masks points at an array of num_masks XIEventMask (declared by hand in
	// x11_input.cpp; no X11/extensions header is included).
	int (*XISelectEvents)(Display*, Window, void* masks, int num_masks) = nullptr;
	int xi2Major = 0, xi2Minor = 0;
	int xi2Opcode = 0;   // the extension's major opcode, for generic events
};

// Loads every group once (the first call does the work and logs one line per
// group; later calls return the same table). SHARED_WINDOW_NO_DLOPEN is a
// comma separated list of groups to treat as missing, for tests:
// xfixes, xtst, xrandr, xi (or xi2), xcursor, xss.
// A null Display gives an empty table and loads nothing.
const X11Libs& X11Libs_Get(Display* dpy);
