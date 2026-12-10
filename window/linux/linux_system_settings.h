#pragma once
// ===========================================================================
// linux_system_settings.h - system-level settings the window asks for: keeping
// the screen awake, and the best-effort restore after a crash.
//
// Xlib-free (see x11_window.h): a Display* is a _XDisplay*, a Window an
// unsigned long, so callers pass theirs unchanged.
// ===========================================================================
struct _XDisplay;

// XScreenSaverSuspend while keepAwake is true, through libXss (dlopen). Acts on
// changes only: the suspend is counted per client by the server. Without
// XScreenSaver (library or server extension) it logs one line and does nothing.
void LinuxSystem_SetKeepAwake(_XDisplay* dpy, unsigned long window, bool keepAwake);

// Declared in linux_private.h too: ungrab, show cursor, undo the root cursor.
// Defined in linux_system_settings.cpp.
void Linux_EmergencyRestore();
