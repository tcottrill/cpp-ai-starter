// ===========================================================================
// x11_present.cpp - GLX context, visual choice and swap, and the Xlib Vulkan
// surface. See x11_present.h.
//
// Ported from AAE: system/graphics/sys_gl.cpp (sys_gl_choose_x11_visual, the GLX
// half of InitOpenGLContext, glchain_set_vsync, glchain_swap_buffers) and
// system/window/linux/glx_present.cpp (GetDrawableSize, the Vulkan surface).
// ===========================================================================
#include "x11_present.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>   // XVisualInfo, for the GLX-matched visual
#include <GL/glx.h>

#include <dlfcn.h>

#include <vector>

#include "linux_log.h"

namespace {

// The ARB context-creation tokens, spelled out so this file does not depend on
// glxext.h being new enough.
constexpr int kContextMajor = 0x2091;       // GLX_CONTEXT_MAJOR_VERSION_ARB
constexpr int kContextMinor = 0x2092;       // GLX_CONTEXT_MINOR_VERSION_ARB
constexpr int kContextProfileMask = 0x9126; // GLX_CONTEXT_PROFILE_MASK_ARB
constexpr int kProfileCore = 0x0001;        // GLX_CONTEXT_CORE_PROFILE_BIT_ARB
constexpr int kProfileCompat = 0x0002;      // GLX_CONTEXT_COMPATIBILITY_PROFILE_BIT_ARB

// glXCreateContextAttribsARB reports a refused version as an X error, and
// Xlib's default error handler ends the process. Swallow it for the one call so
// a refusal becomes a null context, which the caller can fall back from.
int g_contextError = 0;
int ContextErrorHandler(Display*, XErrorEvent* e)
{
	g_contextError = e->error_code ? e->error_code : 1;
	return 0;
}

} // namespace

// ---------------------------------------------------------------------------
// sys_gl_choose_x11_visual, ported.
// ---------------------------------------------------------------------------
void* X11Present::ChooseVisual(void* display, int screen, const LinuxGlRequest& request)
{
	Display* dpy = static_cast<Display*>(display);
	if (!dpy)
		return nullptr;
	m_request = request;

	auto attribsFor = [&](int samples) {
		std::vector<int> a = {
			GLX_X_RENDERABLE,  True,
			GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT,
			GLX_RENDER_TYPE,   GLX_RGBA_BIT,
			GLX_X_VISUAL_TYPE, GLX_TRUE_COLOR,
			GLX_RED_SIZE,      8,
			GLX_GREEN_SIZE,    8,
			GLX_BLUE_SIZE,     8,
			GLX_ALPHA_SIZE,    8,
			GLX_DEPTH_SIZE,    request.depthBits,
			GLX_STENCIL_SIZE,  request.stencilBits,
			GLX_DOUBLEBUFFER,  True,
			GLX_SAMPLE_BUFFERS, samples > 0 ? 1 : 0,
			GLX_SAMPLES,        samples,
			None
		};
		return a;
	};

	int fbCount = 0;
	std::vector<int> attribs = attribsFor(request.samples);
	GLXFBConfig* fbc = glXChooseFBConfig(dpy, screen, attribs.data(), &fbCount);
	if ((!fbc || fbCount == 0) && request.samples > 0) {
		// MSAA is optional - retry without rather than failing outright.
		WLOG_INFO("GLX: no multisample framebuffer config, retrying without MSAA");
		attribs = attribsFor(0);
		fbc = glXChooseFBConfig(dpy, screen, attribs.data(), &fbCount);
	}
	if (!fbc || fbCount == 0) {
		WLOG_ERROR("GLX: no suitable framebuffer config found");
		return nullptr;
	}

	GLXFBConfig chosen = fbc[0];
	XVisualInfo* vi = glXGetVisualFromFBConfig(dpy, chosen);
	XFree(fbc);

	if (!vi) {
		WLOG_ERROR("GLX: glXGetVisualFromFBConfig returned no visual");
		return nullptr;
	}

	m_fbc = chosen;
	WLOG_INFO("GLX: chose visual 0x%lx depth %d for the window",
	          static_cast<unsigned long>(vi->visualid), vi->depth);
	return vi;
}

void X11Present::Attach(void* display, unsigned long window)
{
	m_display = display;
	m_window  = window;
}

void X11Present::Detach()
{
	DestroyContext();
	m_display = nullptr;
	m_window = 0;
	m_fbc = nullptr;
	m_swapCount = 0;
	m_loggedNoContext = false;
}

// ---------------------------------------------------------------------------
// The GLX half of InitOpenGLContext, ported.
//
// The one thing that MUST NOT be simplified: glXCreateContextAttribsARB is an
// EXTENSION entry point and has to be resolved through glXGetProcAddressARB.
// Calling glXCreateContext() instead compiles and runs, but silently yields a
// legacy compatibility context - and a "#version 330 core" shader then fails at
// draw time, far away from the real cause.
// ---------------------------------------------------------------------------
bool X11Present::CreateContext()
{
	Display* dpy = static_cast<Display*>(m_display);
	if (!dpy || !m_window) {
		WLOG_ERROR("LinuxGl_CreateContext: no window yet - call it after Create");
		return false;
	}
	if (!m_fbc) {
		WLOG_ERROR("LinuxGl_CreateContext: no framebuffer config - "
		           "LinuxWindow_RequestGl must be called before Create so the window gets a GLX visual");
		return false;
	}
	if (m_ctx)
		return true;

	typedef GLXContext (*PFNGLXCREATECONTEXTATTRIBSARB)(Display*, GLXFBConfig, GLXContext, Bool, const int*);
	PFNGLXCREATECONTEXTATTRIBSARB createContextAttribs =
		reinterpret_cast<PFNGLXCREATECONTEXTATTRIBSARB>(glXGetProcAddressARB(
			reinterpret_cast<const GLubyte*>("glXCreateContextAttribsARB")));

	if (!createContextAttribs) {
		WLOG_ERROR("GLX: glXCreateContextAttribsARB unavailable - cannot create a "
		           "core profile context, and the 330 core shaders require one");
		return false;
	}

	GLXFBConfig chosen = static_cast<GLXFBConfig>(m_fbc);
	int major = m_request.major, minor = m_request.minor;

	auto tryCreate = [&](int maj, int min) {
		// The profile mask is only meaningful from 3.2.
		const bool hasProfile = (maj > 3) || (maj == 3 && min >= 2);
		int attribs[] = {
			kContextMajor, maj,
			kContextMinor, min,
			kContextProfileMask, m_request.coreProfile ? kProfileCore : kProfileCompat,
			None
		};
		if (!hasProfile)
			attribs[4] = None;
		g_contextError = 0;
		int (*previous)(Display*, XErrorEvent*) = XSetErrorHandler(ContextErrorHandler);
		GLXContext ctx = createContextAttribs(dpy, chosen, nullptr, True, attribs);
		XSync(dpy, False);
		XSetErrorHandler(previous);
		if (g_contextError) {
			if (ctx) glXDestroyContext(dpy, ctx);
			ctx = nullptr;
		}
		return ctx;
	};

	GLXContext ctx = tryCreate(major, minor);
	if (!ctx && (major > 3 || (major == 3 && minor > 3))) {
		WLOG_INFO("GLX: %d.%d context refused, falling back to 3.3", major, minor);
		ctx = tryCreate(3, 3);
	}
	if (!ctx) {
		WLOG_ERROR("GLX: could not create an OpenGL context");
		return false;
	}
	m_ctx = ctx;

	if (!MakeCurrent()) {
		WLOG_ERROR("GLX: glXMakeCurrent failed");
		glXDestroyContext(dpy, ctx);
		m_ctx = nullptr;
		return false;
	}
	WLOG_INFO("GLX: OpenGL context made current (requested %d.%d %s)", m_request.major, m_request.minor,
	          m_request.coreProfile ? "core" : "compatibility");
	return true;
}

bool X11Present::MakeCurrent()
{
	if (!m_display || !m_window || !m_ctx)
		return false;
	return glXMakeCurrent(static_cast<Display*>(m_display), static_cast<GLXDrawable>(m_window),
	                      static_cast<GLXContext>(m_ctx)) != False;
}

// getproc for the generated loader: the caller says which resolver fits the
// context it just made current.
void* X11Present::GetProcAddress(const char* name)
{
	return reinterpret_cast<void*>(glXGetProcAddressARB(reinterpret_cast<const GLubyte*>(name)));
}

void X11Present::SetSwapInterval(int interval)
{
	if (!m_display || !m_window)
		return;

	typedef void (*PFNGLXSWAPINTERVALEXT)(Display*, GLXDrawable, int);
	PFNGLXSWAPINTERVALEXT swapIntervalEXT = reinterpret_cast<PFNGLXSWAPINTERVALEXT>(
		glXGetProcAddressARB(reinterpret_cast<const GLubyte*>("glXSwapIntervalEXT")));
	if (swapIntervalEXT) {
		swapIntervalEXT(static_cast<Display*>(m_display), static_cast<GLXDrawable>(m_window), interval);
		return;
	}

	// MESA and SGI fallbacks, in that order.
	typedef int (*PFNGLXSWAPINTERVALINT)(int);
	PFNGLXSWAPINTERVALINT swapIntervalMESA = reinterpret_cast<PFNGLXSWAPINTERVALINT>(
		glXGetProcAddressARB(reinterpret_cast<const GLubyte*>("glXSwapIntervalMESA")));
	if (swapIntervalMESA) { swapIntervalMESA(interval); return; }

	PFNGLXSWAPINTERVALINT swapIntervalSGI = reinterpret_cast<PFNGLXSWAPINTERVALINT>(
		glXGetProcAddressARB(reinterpret_cast<const GLubyte*>("glXSwapIntervalSGI")));
	if (swapIntervalSGI) { swapIntervalSGI(interval); return; }

	// Say so rather than silently doing nothing - under a compositor vsync is
	// often forced on regardless, and that is worth knowing when timing looks odd.
	WLOG_INFO("SetSwapInterval: no GLX swap-control extension; vsync is compositor-controlled");
}

void X11Present::DestroyContext()
{
	if (m_display && m_ctx) {
		Display* dpy = static_cast<Display*>(m_display);
		glXMakeCurrent(dpy, 0, nullptr);
		glXDestroyContext(dpy, static_cast<GLXContext>(m_ctx));
	}
	m_ctx = nullptr;
}

// glchain_swap_buffers, ported.
void X11Present::SwapBuffers()
{
	// The first three swaps are logged and no more. Per-frame diagnostics do not
	// belong in a build anyone plays; a window that never presents looks the same
	// as a window that was never created, so "is anything drawing?" has to be
	// answerable from the log alone.
	if (m_swapCount < 3) {
		++m_swapCount;
		WLOG_INFO("GLSwapBuffers #%d (dpy=%p win=%lu)", m_swapCount, m_display, m_window);
	}

	if (m_display && m_window && m_ctx) {
		glXSwapBuffers(static_cast<Display*>(m_display), static_cast<GLXDrawable>(m_window));
	} else if (!m_loggedNoContext) {
		m_loggedNoContext = true;
		WLOG_ERROR("SwapBuffers called with no GL context (LinuxGl_CreateContext not done?)");
	}
}

void X11Present::GetDrawableSize(int* w, int* h) const
{
	if (w) *w = 0;
	if (h) *h = 0;
	if (!m_display || !m_window) return;

	Display* dpy = static_cast<Display*>(m_display);
	Window root;
	int x = 0, y = 0;
	unsigned int width = 0, height = 0, border = 0, depth = 0;

	if (XGetGeometry(dpy, static_cast<Drawable>(m_window), &root,
	                 &x, &y, &width, &height, &border, &depth)) {
		if (w) *w = static_cast<int>(width);
		if (h) *h = static_cast<int>(height);
	}
}

// ---------------------------------------------------------------------------
// Vulkan: the X11 twin of the Win32 surface. XLIB rather than XCB: the window
// backend is Xlib and gamescope hosts XWayland, so an Xlib surface is what the
// existing window can supply. The loader is opened at run time, never linked,
// and no Vulkan header is included: the create-info struct is declared here.
// ---------------------------------------------------------------------------
const char* const* X11Present::RequiredVkInstanceExtensions(uint32_t* count) const
{
	static const char* kExtensions[] = { "VK_KHR_surface", "VK_KHR_xlib_surface" };
	if (count) *count = 2;
	return kExtensions;
}

namespace {

// VkXlibSurfaceCreateInfoKHR.
struct XlibSurfaceCreateInfo {
	int            sType;   // VK_STRUCTURE_TYPE_XLIB_SURFACE_CREATE_INFO_KHR = 1000004000
	const void*    pNext;
	unsigned       flags;
	Display*       dpy;
	Window         window;
};

} // namespace

bool X11Present::CreateVkSurface(void* instance, void* outSurface)
{
	if (!instance || !outSurface || !m_display || !m_window) {
		WLOG_ERROR("CreateVkSurface: bad args or no window");
		return false;
	}

	// Runtime load, no link. ".so.1" is the versioned SONAME every loader ships;
	// the unversioned ".so" is a dev-package symlink, tried second so a machine
	// with only the SDK installed still works.
	void* loader = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
	if (!loader)
		loader = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
	if (!loader) {
		const char* err = dlerror();
		WLOG_ERROR("CreateVkSurface: libvulkan.so.1 not found (%s)", err ? err : "no error text");
		return false;
	}

	typedef void (*PFNVoid)();
	typedef PFNVoid (*PFNGetInstanceProcAddr)(void*, const char*);
	typedef int (*PFNCreateXlibSurface)(void*, const XlibSurfaceCreateInfo*, const void*, void*);

	PFNGetInstanceProcAddr gipa =
		reinterpret_cast<PFNGetInstanceProcAddr>(dlsym(loader, "vkGetInstanceProcAddr"));
	PFNCreateXlibSurface createXlibSurface = gipa
		? reinterpret_cast<PFNCreateXlibSurface>(gipa(instance, "vkCreateXlibSurfaceKHR"))
		: nullptr;

	bool ok = false;
	if (createXlibSurface) {
		XlibSurfaceCreateInfo sci{ 1000004000, nullptr, 0, static_cast<Display*>(m_display), static_cast<Window>(m_window) };
		const int r = createXlibSurface(instance, &sci, nullptr, outSurface);
		ok = (r == 0);   // VK_SUCCESS
		if (!ok)
			WLOG_ERROR("CreateVkSurface: vkCreateXlibSurfaceKHR failed (VkResult=%d)", r);
	} else {
		WLOG_ERROR("CreateVkSurface: vkCreateXlibSurfaceKHR not available "
		           "(driver missing VK_KHR_xlib_surface?)");
	}

	// Refcounted: the program holds its own handle on the loader for the
	// session, so dropping this reference does not unload the library.
	dlclose(loader);
	return ok;
}
