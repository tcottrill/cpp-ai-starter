// ===========================================================================
// linux_backend.cpp - GetSystemWindow() on Linux: one forwarding object that
// owns the backend picked at Create, the log callback, and the linux_private.h
// entry points.
//
// The forwarding object exists so the reference GetSystemWindow() returns is
// valid before the backend choice is made (the choice needs the environment and
// can need a connection). It forwards every call to the backend, and answers
// sensibly (nothing created, nothing to do) before Create and after Destroy.
// ===========================================================================
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#include <string>

#include "linux_backend_choice.h"
#include "linux_backend_window.h"
#include "linux_log.h"
#include "linux_private.h"
#include "sys_window.h"
#include "x11_window.h"
#ifdef SHARED_WINDOW_HAVE_WAYLAND
#include "wayland_window.h"
#endif

namespace {

void (*g_logCallback)(int, const char*) = nullptr;

LinuxBackend  g_preference = LinuxBackend::Auto;
LinuxBackend  g_active = LinuxBackend::Auto;
LinuxGlRequest g_glRequest;
bool          g_haveGlRequest = false;

#ifdef SHARED_WINDOW_HAVE_WAYLAND
constexpr bool kBuildHasWayland = true;
#else
constexpr bool kBuildHasWayland = false;
#endif

const char* BackendName(LinuxBackend b)
{
	switch (b) {
	case LinuxBackend::X11: return "X11";
	case LinuxBackend::Wayland: return "Wayland";
	default: return "auto";
	}
}

#ifdef SHARED_WINDOW_HAVE_WAYLAND
// What the session looks like, in one line: four builds of the X11 backend were
// spent assuming the wrong environment, so it is logged before anything else
// can go wrong. `server` names what is about to be used.
void LogSession(const char* server)
{
	const char* sessionType = std::getenv("XDG_SESSION_TYPE");
	const char* desktop = std::getenv("XDG_CURRENT_DESKTOP");
	const char* waylandDisplay = std::getenv("WAYLAND_DISPLAY");
	WLOG_INFO("LinuxWindow: display server = %s, XDG_SESSION_TYPE=%s, XDG_CURRENT_DESKTOP=%s, WAYLAND_DISPLAY=%s",
	          server, sessionType ? sessionType : "(unset)", desktop ? desktop : "(unset)",
	          waylandDisplay ? waylandDisplay : "(unset)");
}
#endif

// ---------------------------------------------------------------------------
// The one window. Owns the backend; forwards everything.
// ---------------------------------------------------------------------------
class LinuxSystemWindow : public ISystemWindow {
public:
	bool Create(const WindowConfig& config, IWindowEvents* events) override
	{
		if (m_backend)
			return false;

		LinuxEnv env{};
		env.waylandDisplay = std::getenv("WAYLAND_DISPLAY");
		env.gamescopeWaylandDisplay = std::getenv("GAMESCOPE_WAYLAND_DISPLAY");
		env.xdgCurrentDesktop = std::getenv("XDG_CURRENT_DESKTOP");
		env.overrideVar = std::getenv("SHARED_WINDOW_BACKEND");
		const BackendDecision decision = ChooseLinuxBackend(g_preference, env, kBuildHasWayland);
		// The first line of the log: which backend and why. A build without Wayland
		// that would have used it says so here, at warning level, once (the reason
		// names it); there is no second line for it.
		Linux_Log(decision.warnNoWaylandBuild ? 1 : 0, "Display backend: %s (%s)", BackendName(decision.backend), decision.reason.c_str());

		// ---- Where the choice is acted on ---------------------------------
		std::unique_ptr<LinuxBackendWindow> backend;
		LinuxBackend which = decision.backend;
		bool sessionLogged = false;
#ifdef SHARED_WINDOW_HAVE_WAYLAND
		if (which == LinuxBackend::Wayland) {
			// A Wayland connect or create failure is not fatal: the X11 backend is
			// the proven path and takes over, with a warning that says why.
			// The one environment line, before the attempt: it needs no connection, and
			// the attempt logs its own lines. (On X11 the X11 backend logs it, because
			// it also says whether the server is XWayland.)
			LogSession("Wayland compositor");
			sessionLogged = true;
			std::unique_ptr<WaylandWindow> wl(new WaylandWindow());
			wl->SetGlRequest(g_haveGlRequest ? &g_glRequest : nullptr);
			std::string why;
			if (!wl->Connect(&why)) {
				WLOG_WARN("LinuxWindow: Wayland connect failed: %s - falling back to X11", why.c_str());
			} else if (!wl->Create(config, events)) {
				WLOG_WARN("LinuxWindow: Wayland window creation failed - falling back to X11");
			} else {
				backend = std::move(wl);
			}
			if (!backend)
				which = LinuxBackend::X11;
		}
#endif
		if (!backend) {
			std::unique_ptr<X11Window> x11(new X11Window());
			x11->SetGlRequest(g_haveGlRequest ? &g_glRequest : nullptr);
			x11->SetSessionLogged(sessionLogged);
			if (!x11->Create(config, events))
				return false;
			backend = std::move(x11);
		}
		// --------------------------------------------------------------------

		m_backend = std::move(backend);
		g_active = which;
		m_exitCode = 0;
		return true;
	}

	void Destroy() override
	{
		if (!m_backend)
			return;
		m_exitCode = m_backend->ExitCode();   // the program reads it after Destroy
		m_backend->Destroy();
		m_backend.reset();
		g_active = LinuxBackend::Auto;
		m_shape = m_sentShape = PointerShape::Arrow;
	}

	bool PumpEvents() override
	{
		if (!m_backend)
			return false;
		// The last shape asked for since the previous pump, and only when it
		// changed: a GUI sets the arrow and then the real shape in every frame,
		// and sending both would make the pointer flicker.
		if (m_shape != m_sentShape) {
			m_sentShape = m_shape;
			m_backend->SetCursorShape(m_shape);
		}
		return m_backend->PumpEvents();
	}

	const WindowState& State() const override
	{
		static const WindowState s_none;
		return m_backend ? m_backend->State() : s_none;
	}
	int   ClientWidth()  const override { return m_backend ? m_backend->ClientWidth() : 0; }
	int   ClientHeight() const override { return m_backend ? m_backend->ClientHeight() : 0; }
	float DpiScale()     const override { return m_backend ? m_backend->DpiScale() : 1.0f; }

	void SetFullscreen(bool fullscreen) override { if (m_backend) m_backend->SetFullscreen(fullscreen); }
	void ToggleBorderlessFullscreen() override { if (m_backend) m_backend->ToggleBorderlessFullscreen(); }
	void SetTitle(const char* utf8) override { if (m_backend) m_backend->SetTitle(utf8); }

	void SetCursorVisible(bool visible) override { if (m_backend) m_backend->SetCursorVisible(visible); }
	void EnableCursorClip(bool enable) override { if (m_backend) m_backend->EnableCursorClip(enable); }
	void ForceCursorClipUpdate() override { if (m_backend) m_backend->ForceCursorClipUpdate(); }
	void SetMousePos(int x, int y) override { if (m_backend) m_backend->SetMousePos(x, y); }
	void GetMousePos(int* x, int* y) const override
	{
		if (m_backend) { m_backend->GetMousePos(x, y); return; }
		if (x) *x = 0;
		if (y) *y = 0;
	}
	void SetCursorImage(const uint32_t* argb, int w, int h, int hotX, int hotY) override
	{
		if (m_backend) m_backend->SetCursorImage(argb, w, h, hotX, hotY);
	}
	void SetCursorShape(PointerShape shape) override { if (m_backend) m_shape = shape; }   // sent by PumpEvents
	bool GetClipboardText(std::string& utf8) override
	{
		utf8.clear();
		return m_backend && m_backend->GetClipboardText(utf8);
	}
	bool SetClipboardText(const std::string& utf8) override { return m_backend && m_backend->SetClipboardText(utf8); }

	void RequestQuit(int exitCode) override
	{
		if (m_backend) m_backend->RequestQuit(exitCode);
		else m_exitCode = exitCode;
	}
	int ExitCode() const override { return m_backend ? m_backend->ExitCode() : m_exitCode; }

	void* NativeHandle() const override { return m_backend ? m_backend->NativeHandle() : nullptr; }
	IPresentSurface* Presentation() override { return m_backend ? m_backend->Presentation() : nullptr; }

	LinuxBackendWindow* Backend() { return m_backend.get(); }

private:
	std::unique_ptr<LinuxBackendWindow> m_backend;
	int m_exitCode = 0;
	PointerShape m_shape = PointerShape::Arrow;       // asked for
	PointerShape m_sentShape = PointerShape::Arrow;   // what the backend was last told
};

LinuxSystemWindow& TheWindow()
{
	static LinuxSystemWindow s_window;
	return s_window;
}

} // namespace

// ===========================================================================
// ISystemWindow entry points and the log
// ===========================================================================
ISystemWindow& GetSystemWindow()
{
	return TheWindow();
}

void Window_SetLogCallback(void (*callback)(int level, const char* message))
{
	g_logCallback = callback;
}

void Linux_Log(int level, const char* fmt, ...)
{
	if (!g_logCallback || !fmt)
		return;
	char buf[1024];
	va_list args;
	va_start(args, fmt);
	vsnprintf(buf, sizeof(buf), fmt, args);
	va_end(args);
	g_logCallback(level, buf);
}

// ===========================================================================
// linux_private.h
// ===========================================================================
void LinuxWindow_SetBackendPreference(LinuxBackend preference) { g_preference = preference; }
LinuxBackend LinuxWindow_BackendPreference() { return g_preference; }
LinuxBackend LinuxWindow_ActiveBackend() { return g_active; }

// -x11 and -wayland, exactly; argv[0] is the program. The last one wins.
bool LinuxWindow_ApplyArgs(int argc, char** argv)
{
	bool seen = false;
	for (int i = 1; i < argc; ++i) {
		if (!argv || !argv[i])
			continue;
		if (std::strcmp(argv[i], "-x11") == 0) {
			g_preference = LinuxBackend::X11;
			seen = true;
		} else if (std::strcmp(argv[i], "-wayland") == 0) {
			g_preference = LinuxBackend::Wayland;
			seen = true;
		}
	}
	return seen;
}

void LinuxWindow_RequestGl(const LinuxGlRequest& request)
{
	g_glRequest = request;
	g_haveGlRequest = true;
}

bool LinuxGl_CreateContext()
{
	LinuxBackendWindow* b = TheWindow().Backend();
	if (!b) { WLOG_ERROR("LinuxGl_CreateContext: no window yet"); return false; }
	return b->GlCreateContext();
}

bool LinuxGl_MakeCurrent()
{
	LinuxBackendWindow* b = TheWindow().Backend();
	return b && b->GlMakeCurrent();
}

void* LinuxGl_GetProcAddress(const char* name)
{
	LinuxBackendWindow* b = TheWindow().Backend();
	return b ? b->GlGetProcAddress(name) : nullptr;
}

void LinuxGl_SetSwapInterval(int interval)
{
	if (LinuxBackendWindow* b = TheWindow().Backend())
		b->GlSetSwapInterval(interval);
}

void LinuxGl_DestroyContext()
{
	if (LinuxBackendWindow* b = TheWindow().Backend())
		b->GlDestroyContext();
}

// nullptr / 0 on Wayland.
void* LinuxWindow_X11Display()
{
	LinuxBackendWindow* b = TheWindow().Backend();
	return b ? b->X11Display() : nullptr;
}

unsigned long LinuxWindow_X11Window()
{
	LinuxBackendWindow* b = TheWindow().Backend();
	return b ? b->X11WindowId() : 0;
}

void LinuxWindow_SetIcon(const uint32_t* argb, int w, int h)
{
	if (LinuxBackendWindow* b = TheWindow().Backend())
		b->SetIcon(argb, w, h);
}

bool LinuxWindow_RequestClientSize(int w, int h)
{
	LinuxBackendWindow* b = TheWindow().Backend();
	return b && b->RequestClientSize(w, h);
}

double LinuxWindow_RefreshHz()
{
	LinuxBackendWindow* b = TheWindow().Backend();
	return b ? b->RefreshHz() : 0.0;
}

// Linux_EmergencyRestore is defined in linux_system_settings.cpp.
