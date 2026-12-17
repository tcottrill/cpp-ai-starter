#pragma once
// ===========================================================================
// x11_window.h - the X11 window: ISystemWindow and IPresentSurface for Linux.
//
// PRIVATE to the Linux backend. Programs reach the window through
// GetSystemWindow() (sys_window.h) and, for Linux-only glue, linux_private.h.
//
// NO Xlib IN THIS HEADER. <X11/Xlib.h> #defines Bool, None, Status, Success
// and KeyPress; any header that pulls it in poisons every translation unit
// downstream, and `None` in particular collides with ordinary enum names to
// produce errors nowhere near their cause. Xlib handles are held here as
// unsigned long (an XID is one) and a forward-declared _XDisplay.
// ===========================================================================
#include "linux_backend_window.h"
#include "linux_private.h"
#include "sys_window.h"
#include "x11_cursor.h"
#include "x11_exchange.h"
#include "x11_present.h"
#include "x11_text.h"

struct _XDisplay;
union _XEvent;

class X11Window : public LinuxBackendWindow {
public:
	X11Window() = default;
	~X11Window() override;

	// Before Create. With a request the window gets its visual from the GLX
	// framebuffer config; without one the default visual is used.
	void SetGlRequest(const LinuxGlRequest* request) override;

	// Before Create. True when linux_backend.cpp has already logged the session
	// line (a Wayland attempt came first and failed): Create then logs only what
	// is X11's own, whether the server is XWayland, and not a second session line.
	void SetSessionLogged(bool logged) { m_sessionLogged = logged; }

	bool Create(const WindowConfig& config, IWindowEvents* events) override;
	void Destroy() override;
	bool PumpEvents() override;

	const WindowState& State() const override { return m_state; }
	int   ClientWidth()  const override { return m_state.clientWidth; }
	int   ClientHeight() const override { return m_state.clientHeight; }
	float DpiScale()     const override { return m_state.dpiScale; }

	void SetFullscreen(bool fullscreen) override;
	void ToggleBorderlessFullscreen() override;
	void SetTitle(const char* utf8) override;

	void SetCursorVisible(bool visible) override;
	void EnableCursorClip(bool enable) override;
	void ForceCursorClipUpdate() override;
	void SetMousePos(int x, int y) override;
	void GetMousePos(int* x, int* y) const override;
	void SetCursorImage(const uint32_t* argb, int w, int h, int hotX, int hotY) override;
	void SetCursorShape(PointerShape shape) override;
	bool GetClipboardText(std::string& utf8) override;
	bool SetClipboardText(const std::string& utf8) override;

	void RequestQuit(int exitCode) override;
	int  ExitCode() const override { return m_exitCode; }

	void* NativeHandle() const override;
	IPresentSurface* Presentation() override { return &m_present; }

	// The Linux-only calls of linux_private.h.
	X11Present&   Present() { return m_present; }
	void*         DisplayHandle() const { return m_dpy; }
	unsigned long WindowId() const { return m_win; }
	double        RefreshHz() const override;   // the monitor holding the window's center, 0 = unknown

	// LinuxBackendWindow
	bool  GlCreateContext() override { return m_present.CreateContext(); }
	bool  GlMakeCurrent() override { return m_present.MakeCurrent(); }
	void* GlGetProcAddress(const char* name) override { return m_present.GetProcAddress(name); }
	void  GlSetSwapInterval(int interval) override { m_present.SetSwapInterval(interval); }
	void  GlDestroyContext() override { m_present.DestroyContext(); }
	void*         X11Display() const override { return m_dpy; }
	unsigned long X11WindowId() const override { return m_win; }
	void SetIcon(const uint32_t* argb, int w, int h) override;
	bool RequestClientSize(int w, int h) override;

private:
	// Interned once at Create.
	struct Atoms {
		unsigned long wmProtocols = 0, wmDeleteWindow = 0, netWmPing = 0;
		unsigned long netWmState = 0, netWmStateFullscreen = 0, netWmStateHidden = 0;
		unsigned long netWmName = 0, utf8String = 0, netWmPid = 0;
		unsigned long netFrameExtents = 0, netWmBypassCompositor = 0, netWorkarea = 0;
	};

	IWindowEvents& Events();
	void  ApplyFullscreen(bool fullscreen);
	void  SyncCursorState();
	void  ReadWmState();
	void  UpdateWindowedRect();
	void  CorrectFrameExtents();
	void  MoveOntoItsMonitor();
	void  HandleConfigure(int w, int h);
	void  SetMinimized(bool minimized);
	void  ReadDpiScale();
	void  ReportEnvironment();
	void  ReportMapState(const char* when);
	void  StoreTitle(const std::string& utf8);

	// x11_input.cpp: keyboard, text, pointer and raw motion. x11_window.cpp only
	// routes events to these.
	void  InitInput();
	void  ShutdownInput();
	void  ReleaseHeldInput();                    // before OnFocusChanged(false)
	void  HandleKey(const _XEvent& ev, bool press);
	void  HandleButton(const _XEvent& ev, bool press);
	void  HandleMotion(const _XEvent& ev);
	void  HandleCrossing(const _XEvent& ev);
	void  HandleGeneric(_XEvent& ev);            // XInput2 raw motion

	_XDisplay*    m_dpy = nullptr;
	unsigned long m_win = 0;
	unsigned long m_root = 0;
	unsigned long m_colormap = 0;      // for the GLX visual, freed at Destroy
	int           m_screen = 0;
	Atoms         m_atoms;

	WindowConfig   m_config;
	WindowState    m_state;
	IWindowEvents* m_events = nullptr;
	X11Present     m_present;
	LinuxGlRequest m_glRequest;
	bool           m_haveGlRequest = false;

	bool m_quit = false;
	int  m_exitCode = 0;
	bool m_sessionLogged = false;

	int  m_realW = 0, m_realH = 0;       // what the server holds; State() reads 0 x 0 while minimized
	int  m_windowedW = 0, m_windowedH = 0;   // gamescope: the size to go back to after fullscreen
	// Size hints: the client size a fixed-size window is pinned to, and the frame
	// position the hints ask for.
	int  m_fixedW = 0, m_fixedH = 0;
	int  m_hintX = 0, m_hintY = 0;

	// The one-time frame-extents correction (x11_window.cpp CorrectFrameExtents):
	// where the window was placed, and the work area it was centered in.
	bool m_extentsPending = false;
	int  m_extentsX = 0, m_extentsY = 0, m_extentsW = 0, m_extentsH = 0;
	SysRect m_extentsWork;

	// Fullscreen nudged the window onto its monitor; leaving puts it back here.
	bool m_restoreMoved = false;
	int  m_restoreX = 0, m_restoreY = 0;

	// Input (x11_input.cpp). The held tables mirror win32_window.cpp's: what the
	// program was told is down, so a focus loss can release it.
	X11Text  m_text;
	unsigned char m_keyState[256] = {};   // by X keycode: 0 up, 1 down and reported, 2 down and consumed by the window
	uint32_t m_keyWKey[256] = {};         // the WKEY_* reported for that keycode
	bool     m_buttonHeld[5] = {};        // by PointerButton
	bool     m_pointerInside = false;
	bool     m_rawMotion = false;         // XI_RawMotion is selected on the root
	int      m_xi2Opcode = 0;
	int      m_unknownKeyLog = 0;

	X11Cursor m_cursor;                 // hide, confine, priming, restore (x11_cursor.h)
	X11Exchange m_exchange;             // clipboard and dropped files (x11_exchange.h)
	bool m_reportedViewable = false;

	// Caps the repeated logging (AAE's focusLogCount pattern).
	int  m_focusLogCount = 0;
	int  m_clickLogCount = 0;
	int  m_configureLogCount = 0;
};
