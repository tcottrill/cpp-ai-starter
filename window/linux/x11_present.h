#pragma once
// ===========================================================================
// x11_present.h - IPresentSurface for the X11 window: the GLX context and swap,
// and the Xlib Vulkan surface.
//
// Separate from x11_window.cpp on purpose (as AAE separates glx_present from
// linux_window): presentation is not windowing, and it keeps GL out of the
// window code. No Xlib or GL header here; handles are void* / unsigned long so
// this header can be included anywhere.
// ===========================================================================
#include "linux_private.h"
#include "sys_window.h"

class X11Present : public IPresentSurface {
public:
	// Step 1, BEFORE the window exists: chooses the GLX framebuffer config for
	// the request and returns an XVisualInfo* (void*, free it with XFree) whose
	// visual and depth the window must be created with. nullptr when GLX cannot
	// supply one.
	//
	// MUST be called BEFORE the X window is created, and the returned visual MUST
	// be the one XCreateWindow uses (with a colormap made from it).
	//
	// GLX requires the drawable's visual to be compatible with the context's
	// framebuffer config. Creating the window with CopyFromParent and *then*
	// picking an FBConfig independently is the classic way to get a window that
	// makes a context, reports no error, swaps happily - and displays nothing.
	void* ChooseVisual(void* display, int screen, const LinuxGlRequest& request);

	// Step 2, once the window exists. Without a GL request the window is not
	// used for GL and the Vulkan surface is all this offers.
	void Attach(void* display, unsigned long window);
	void Detach();   // destroys the GL context first

	// The Linux_Gl* functions of linux_private.h land here.
	bool  CreateContext();
	bool  MakeCurrent();
	void* GetProcAddress(const char* name);
	void  SetSwapInterval(int interval);
	void  DestroyContext();

	// IPresentSurface
	void SwapBuffers() override;
	void GetDrawableSize(int* w, int* h) const override;
	const char* const* RequiredVkInstanceExtensions(uint32_t* count) const override;
	bool CreateVkSurface(void* instance, void* outSurface) override;

private:
	void*         m_display = nullptr;
	unsigned long m_window  = 0;
	void*         m_fbc     = nullptr;   // GLXFBConfig from ChooseVisual
	void*         m_ctx     = nullptr;   // GLXContext
	LinuxGlRequest m_request;
	int           m_swapCount = 0;       // caps the swap logging
	bool          m_loggedNoContext = false;
};
