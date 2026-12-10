#pragma once
// ===========================================================================
// linux_backend_window.h - what linux_backend.cpp needs from a Linux backend
// beyond ISystemWindow: the GL calls of linux_private.h and the few handles.
//
// X11Window and WaylandWindow implement it, so the linux_private.h functions
// forward to whichever backend was created without an #ifdef forest.
//
// PRIVATE to the Linux backends. No X11, Wayland or GL header here.
// ===========================================================================
#include <cstdint>

#include "linux_private.h"
#include "sys_window.h"

class LinuxBackendWindow : public ISystemWindow {
public:
	// Before Create. With a request the window is made ready for GL (X11: the
	// visual comes from the GLX framebuffer config; Wayland: the EGL binding is
	// made by LinuxGl_CreateContext); without one the window is not used for GL.
	virtual void SetGlRequest(const LinuxGlRequest* request) = 0;

	// The LinuxGl_* functions of linux_private.h land here.
	virtual bool  GlCreateContext() = 0;
	virtual bool  GlMakeCurrent() = 0;
	virtual void* GlGetProcAddress(const char* name) = 0;
	virtual void  GlSetSwapInterval(int interval) = 0;
	virtual void  GlDestroyContext() = 0;

	// X11 handles; nullptr / 0 on Wayland.
	virtual void*         X11Display() const { return nullptr; }
	virtual unsigned long X11WindowId() const { return 0; }

	// Refresh of the monitor the window is on, 0 = unknown.
	virtual double RefreshHz() const = 0;

	// _NET_WM_ICON on X11; a logged no-op on Wayland (the icon comes from the
	// .desktop file the app id names).
	virtual void SetIcon(const uint32_t* argb, int w, int h) = 0;

	// Asks for a client size in physical pixels. X11: XResizeWindow. Wayland: a
	// size request (the compositor may clamp it); the answer arrives as OnResize.
	// False when the request could not be made.
	virtual bool RequestClientSize(int w, int h) = 0;
};
