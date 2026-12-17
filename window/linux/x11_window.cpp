// ===========================================================================
// x11_window.cpp - the X11 window: creation, placement, the event pump,
// fullscreen, title and the plain cursor attribute.
//
// Ported from AAE's linux_window.cpp (create, map, ConfigureNotify, focus,
// WM_DELETE, fullscreen, DPI, title, the cursor attribute) with UltraHLE's
// gamescope fullscreen. The behavior on the shared contract (State() kept true
// from events, OnResize only on a real change, RequestQuit/ExitCode, the close
// handshake) follows win32_window.cpp.
//
// The cursor (hide, confine, priming, restore) is x11_cursor.cpp; this file
// calls it from the hook points: Create, EnterNotify, focus, ButtonPress, the
// tail of every pump, Destroy.
//
// Keyboard, text, pointer and raw motion are x11_input.cpp (events routed from
// the pump here). Not here yet, by plan: the Wayland window (5.x).
// ===========================================================================
#include "x11_window.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>   // XVisualInfo, XSizeHints, XClassHint
#include <X11/Xatom.h>
#include <X11/Xresource.h>

#include <unistd.h>

#include <cstdlib>
#include <cstring>

#include "linux_backend_choice.h"
#include "linux_log.h"
#include "linux_system_settings.h"
#include "window_layout.h"
#include "x11_libs.h"
#include "x11_monitors.h"

namespace {

// Title-bar allowance for a frame we cannot measure before mapping
// (_NET_FRAME_EXTENTS only arrives afterwards). 48 covers Breeze (~30) and
// Adwaita/Mutter (~37) title bars.
constexpr int kX11FrameAllowance = 48;

// gamescope (SteamOS game mode): GAMESCOPE_WAYLAND_DISPLAY set, or
// XDG_CURRENT_DESKTOP containing "gamescope" (UltraHLE's test, through the
// shared pure function).
bool RunningUnderGamescope()
{
	LinuxEnv env{};
	env.waylandDisplay = getenv("WAYLAND_DISPLAY");
	env.gamescopeWaylandDisplay = getenv("GAMESCOPE_WAYLAND_DISPLAY");
	env.xdgCurrentDesktop = getenv("XDG_CURRENT_DESKTOP");
	env.overrideVar = nullptr;
	return IsGamescope(env);
}

} // namespace

X11Window::~X11Window()
{
	Destroy();
}

void X11Window::SetGlRequest(const LinuxGlRequest* request)
{
	m_haveGlRequest = (request != nullptr);
	if (request)
		m_glRequest = *request;
}

IWindowEvents& X11Window::Events()
{
	static IWindowEvents s_none;
	return m_events ? *m_events : s_none;
}

bool X11Window::Create(const WindowConfig& config, IWindowEvents* events)
{
	if (m_dpy)
		return false;

	m_config = config;
	m_events = events;
	m_state = WindowState{};
	m_quit = false;
	m_exitCode = 0;
	m_reportedViewable = false;
	m_focusLogCount = 0;
	m_clickLogCount = 0;
	m_configureLogCount = 0;
	m_windowedW = m_windowedH = 0;

	m_dpy = XOpenDisplay(nullptr);
	if (!m_dpy) {
		// Naming DISPLAY in the message matters: under WSL and over SSH a
		// missing or wrong DISPLAY is far and away the most common cause, and
		// "cannot open display" alone sends people looking at the GPU.
		const char* disp = getenv("DISPLAY");
		WLOG_ERROR("XOpenDisplay failed (DISPLAY=%s). No X server reachable.",
		           disp ? disp : "<unset>");
		return false;
	}
	Display* dpy = m_dpy;
	m_screen = DefaultScreen(dpy);
	m_root = RootWindow(dpy, m_screen);

	// Unwinds a failed Create: the display closes, nothing is left half made.
	auto fail = [&]() {
		if (m_colormap) { XFreeColormap(dpy, m_colormap); m_colormap = 0; }
		m_cursor.Shutdown();
		m_exchange.Shutdown();
		XCloseDisplay(dpy);
		m_dpy = nullptr;
		m_root = 0;
		m_state = WindowState{};
		return false;
	};

	ReportEnvironment();
	const X11Libs& libs = X11Libs_Get(dpy);   // loads every optional extension library once, one log line each

	m_atoms.wmProtocols = XInternAtom(dpy, "WM_PROTOCOLS", False);
	m_atoms.wmDeleteWindow = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
	m_atoms.netWmPing = XInternAtom(dpy, "_NET_WM_PING", False);
	m_atoms.netWmState = XInternAtom(dpy, "_NET_WM_STATE", False);
	m_atoms.netWmStateFullscreen = XInternAtom(dpy, "_NET_WM_STATE_FULLSCREEN", False);
	m_atoms.netWmStateHidden = XInternAtom(dpy, "_NET_WM_STATE_HIDDEN", False);
	m_atoms.netWmName = XInternAtom(dpy, "_NET_WM_NAME", False);
	m_atoms.utf8String = XInternAtom(dpy, "UTF8_STRING", False);
	m_atoms.netWmPid = XInternAtom(dpy, "_NET_WM_PID", False);
	m_atoms.netFrameExtents = XInternAtom(dpy, "_NET_FRAME_EXTENTS", False);
	m_atoms.netWmBypassCompositor = XInternAtom(dpy, "_NET_WM_BYPASS_COMPOSITOR", False);
	m_atoms.netWorkarea = XInternAtom(dpy, "_NET_WORKAREA", False);

	int w = m_config.clientWidth  > 0 ? m_config.clientWidth  : 1024;
	int h = m_config.clientHeight > 0 ? m_config.clientHeight : 768;

	// Placement inside the WORK AREA of the chosen monitor, not the whole display.
	// With a bottom taskbar a window centered on the full screen had its lower edge
	// under the panel. The frame's title bar sits ABOVE the client (NorthWest
	// gravity places the frame at x,y), so it is counted in the height being
	// centered; the first _NET_FRAME_EXTENTS corrects the estimate (see
	// CorrectFrameExtents).
	const std::vector<LinuxMonitor> monitors = X11_ListMonitors(dpy, libs);
	const int monitorIndex = PickMonitor(monitors, m_config.startingMonitor, m_config.startingMonitorId);
	const LinuxMonitor& monitor = monitors[static_cast<size_t>(monitorIndex)];
	const SysRect workArea = monitor.work;
	SysRect screenWa;
	const bool haveWa = X11_ReadWorkArea(dpy, &screenWa);
	for (size_t i = 0; i < monitors.size(); ++i)
		WLOG_INFO("LinuxWindow: monitor %zu: \"%s\"%s %dx%d at %d,%d, %.2f Hz", i + 1, monitors[i].id.c_str(),
		          monitors[i].primary ? " (primary)" : "", monitors[i].rect.width(), monitors[i].rect.height(),
		          monitors[i].rect.left, monitors[i].rect.top, monitors[i].refreshHz);
	const winlayout::FrameSize frame{ 0, kX11FrameAllowance };

	SysRect outer;
	if (m_config.fitAspectToWorkArea) {
		float aspect = m_config.aspectRatio;
		if (aspect <= 0.0f)
			aspect = static_cast<float>(w) / static_cast<float>(h);
		outer = winlayout::AspectFitWindowRect(aspect, frame, workArea, &w, &h);
	} else {
		outer = winlayout::ClassicWindowRect(w, h, frame, workArea, m_config.center);
	}
	const int x = outer.left;
	const int y = outer.top;
	m_state.windowedRect = outer;
	WLOG_INFO("LinuxWindow: monitor %d of %zu (%s), %s %dx%d+%d+%d -> window %dx%d at %d,%d",
	          monitorIndex + 1, monitors.size(), monitor.id.empty() ? "no id" : monitor.id.c_str(),
	          haveWa ? "work area" : "no _NET_WORKAREA, monitor", workArea.width(), workArea.height(),
	          workArea.left, workArea.top, w, h, x, y);

	// gamescope has no EWMH window manager and ignores the fullscreen state: it
	// scales whatever size the window has to the output. A fullscreen start there
	// is created at the X screen size and remembers the windowed size.
	const bool gamescope = RunningUnderGamescope();
	int createW = w, createH = h, createX = x, createY = y;
	if (m_config.fullscreen && gamescope) {
		m_windowedW = w;
		m_windowedH = h;
		createX = createY = 0;
		createW = DisplayWidth(dpy, m_screen);
		createH = DisplayHeight(dpy, m_screen);
	} else if (m_config.fullscreen) {
		// A fullscreen start goes to the chosen monitor: the window manager puts a
		// fullscreen window on the monitor it is on, so it is created there.
		createX = monitor.rect.left;
		createY = monitor.rect.top;
	}
	m_fixedW = w;
	m_fixedH = h;
	m_hintX = createX;
	m_hintY = createY;

	// The frame-extents correction: windowed starts only, never under gamescope
	// (no window manager, no frame), and only while nobody has touched the window.
	m_extentsPending = !m_config.fullscreen && !gamescope;
	m_extentsX = x;
	m_extentsY = y;
	m_extentsW = w;
	m_extentsH = h;
	m_extentsWork = workArea;

	// ORDER MATTERS. The GL framebuffer config must be chosen FIRST, and this
	// window created with ITS visual - GLX requires the drawable's visual to be
	// compatible with the context's FBConfig. Creating the window with
	// CopyFromParent and picking an FBConfig afterwards yields a window that
	// makes a context, reports no error, swaps buffers happily, and displays
	// nothing whatsoever. With no GL request the default visual is used.
	XVisualInfo* vi = nullptr;
	if (m_haveGlRequest) {
		vi = static_cast<XVisualInfo*>(m_present.ChooseVisual(dpy, m_screen, m_glRequest));
		if (!vi) {
			WLOG_ERROR("LinuxWindow: no GLX-compatible visual available");
			return fail();
		}
	}

	XSetWindowAttributes swa{};
	swa.background_pixel = BlackPixel(dpy, m_screen);
	swa.border_pixel = 0;
	// StructureNotify gives resize and map; FocusChange the focus state;
	// PropertyChange the WM's _NET_WM_STATE (fullscreen, minimized) and
	// _NET_FRAME_EXTENTS. Key, button-release and motion masks carry the program's
	// input (x11_input.cpp); with the cursor unit's pointer grab (owner_events
	// True) the same button and motion events arrive through the grab, once: an
	// event is delivered to this client once, however many selections match it.
	//
	// EnterWindowMask is here for XWayland, and it is the piece that was missing.
	// Under a Wayland compositor the pointer image belongs to the compositor, and
	// wl_pointer.set_cursor is only legal with the serial from a wl_pointer.enter -
	// so XDefineCursor, the CWCursor attribute, the grab cursor and even
	// XFixesHideCursor are ALL silently dropped until the pointer has entered our
	// surface. EnterNotify is how we find out that the serial exists, and the
	// handler re-sends the cursor at that instant. Without it the first legal
	// moment came from the user physically moving the mouse, which is precisely
	// the reported symptom.
	//
	// ButtonPress is window MANAGEMENT here, not game input: X11 delivers it only
	// when the click lands on OUR window, so a click can ask for confinement back
	// (when it is on and was lost) without reacting to clicks elsewhere on the
	// desktop. The click is also delivered to the program.
	swa.event_mask = StructureNotifyMask | FocusChangeMask | PropertyChangeMask |
	                 EnterWindowMask | LeaveWindowMask | ButtonPressMask | ButtonReleaseMask |
	                 KeyPressMask | KeyReleaseMask | PointerMotionMask;
	unsigned long valueMask = CWBackPixel | CWBorderPixel | CWEventMask;
	int depth = CopyFromParent;
	Visual* visual = CopyFromParent;
	if (vi) {
		// A colormap for the CHOSEN visual. Without one, XCreateWindow fails with
		// BadMatch whenever that visual differs from the root's.
		m_colormap = XCreateColormap(dpy, m_root, vi->visual, AllocNone);
		swa.colormap = m_colormap;
		valueMask |= CWColormap;
		depth = vi->depth;
		visual = vi->visual;
	}

	// The blank cursor is created HERE, from the root drawable, so it can be
	// handed to XCreateWindow as the window's own cursor attribute when the
	// window starts hidden. That makes hiding immune to startup timing: applying
	// it afterwards with XDefineCursor is a request the server acts on when it
	// next evaluates the pointer over this window, and on SteamOS/gamescope that
	// did not happen until the mouse was physically moved. A window CREATED with
	// the attribute has never had any other cursor to show, so there is no event
	// to wait for and no state to re-assert.
	m_cursor.Init(dpy, m_root, libs);
	if (const Cursor creation = m_cursor.CreationCursor(!m_config.cursorVisible)) {
		swa.cursor = creation;
		valueMask |= CWCursor;
	}

	m_win = XCreateWindow(dpy, m_root, createX, createY, static_cast<unsigned>(createW),
	                      static_cast<unsigned>(createH), 0, depth, InputOutput, visual, valueMask, &swa);
	if (vi)
		XFree(vi);
	if (!m_win) {
		WLOG_ERROR("XCreateWindow failed");
		return fail();
	}

	// The cursor unit takes the starting state before the map: a window that starts
	// hidden has the display-level and root levers applied now, not on a frame that
	// may be a long time coming. The grab itself waits for the window to be viewable
	// (EnableCursorClip below, then the retry in PumpEvents).
	m_cursor.Attach(m_win, !m_config.cursorVisible, m_config.cursorClip, m_config.cursorClipAllowed);
	m_exchange.Attach(m_dpy, m_win, m_root, [this](const std::vector<std::string>& paths, int x, int y) {
		Events().OnFilesDropped(paths, x, y);
	});

	// Title, class, pid, protocols.
	StoreTitle(m_config.title);

	// WM_CLASS from nativeClassName; the .desktop file name must match it.
	if (XClassHint* hint = XAllocClassHint()) {
		std::string cls = m_config.nativeClassName;
		hint->res_name = &cls[0];
		hint->res_class = &cls[0];
		XSetClassHint(dpy, m_win, hint);
		XFree(hint);
	}

	{
		const unsigned long pid = static_cast<unsigned long>(getpid());
		XChangeProperty(dpy, m_win, m_atoms.netWmPid, XA_CARDINAL, 32, PropModeReplace,
		                reinterpret_cast<const unsigned char*>(&pid), 1);
	}

	// WM_DELETE_WINDOW is the close button; _NET_WM_PING is the window manager's
	// "are you still there", answered in PumpEvents so it never calls us frozen.
	{
		Atom protocols[2] = { m_atoms.wmDeleteWindow, m_atoms.netWmPing };
		XSetWMProtocols(dpy, m_win, protocols, 2);
	}
	if (XWMHints* wmHints = XAllocWMHints()) {
		wmHints->flags = InputHint;
		wmHints->input = True;
		XSetWMHints(dpy, m_win, wmHints);
		XFree(wmHints);
	}

	// Without WM_NORMAL_HINTS PPosition most WMs ignore XCreateWindow's x/y and
	// run their own placement, so the work-area centering above would be lost.
	// The same call carries the minimum size, the fixed size of a window that is
	// not resizable and the locked aspect (x11_monitors.cpp).
	X11_ApplyNormalHints(dpy, m_win, m_config, createX, createY, w, h, m_config.fullscreen);
	X11_SetBypassCompositor(dpy, m_win, m_config.fullscreen);

	// A fullscreen start asks through the window's own property: a window that is
	// not mapped yet takes its initial _NET_WM_STATE from there (EWMH), which is
	// cleaner than mapping it windowed and asking for a switch afterwards.
	if (m_config.fullscreen) {
		const long state[1] = { static_cast<long>(m_atoms.netWmStateFullscreen) };
		XChangeProperty(dpy, m_win, m_atoms.netWmState, XA_ATOM, 32, PropModeReplace,
		                reinterpret_cast<const unsigned char*>(state), 1);
		m_state.fullscreen = true;
	}

	XMapWindow(dpy, m_win);
	// XSync, not XFlush: XMapWindow is asynchronous, and everything after this
	// (the GLX context, the pointer grab) assumes the window is actually
	// viewable. XFlush only pushes the request out; XSync waits for the server
	// to have processed it.
	XSync(dpy, False);

	// Report what the SERVER thinks, not what we asked for. A window that is
	// created and mapped without error can still be unviewable or zero-sized,
	// and that looks identical to "no window appeared" from the outside.
	{
		XWindowAttributes wa{};
		if (XGetWindowAttributes(dpy, m_win, &wa)) {
			const char* st = (wa.map_state == IsViewable)   ? "IsViewable"
			               : (wa.map_state == IsUnviewable) ? "IsUnviewable"
			                                                : "IsUnmapped";
			WLOG_INFO("LinuxWindow: server reports map_state=%s geometry=%dx%d at %d,%d",
			          st, wa.width, wa.height, wa.x, wa.y);
			m_realW = wa.width;
			m_realH = wa.height;
			if (wa.map_state == IsViewable)
				m_reportedViewable = true;
		} else {
			WLOG_ERROR("LinuxWindow: XGetWindowAttributes failed after mapping");
			m_realW = createW;
			m_realH = createH;
		}
	}
	m_state.clientWidth = m_realW;
	m_state.clientHeight = m_realH;

	ReadDpiScale();

	// Who has the keyboard focus right now; FocusIn/FocusOut keep it current.
	{
		Window focus = None; int revert = 0;
		XGetInputFocus(dpy, &focus, &revert);
		m_state.focused = (focus == m_win);
	}

	// Confinement asked for in the config: try the grab now. A window the window
	// manager has not mapped yet answers GrabNotViewable, and the retry in
	// PumpEvents takes it once the window is on screen.
	m_cursor.Reapply();
	SyncCursorState();

	// Keep the screen awake while the window is the active one.
	if (m_config.keepAwakeWhileActive && m_state.focused)
		LinuxSystem_SetKeepAwake(dpy, m_win, true);

	// Hand the target to presentation before anyone tries to make a context.
	m_present.Attach(dpy, m_win);

	// Keyboard, text and raw motion.
	InitInput();

	WLOG_INFO("LinuxWindow: %dx%d at %d,%d (dpi scale %.2f)%s", m_realW, m_realH, x, y,
	          m_state.dpiScale, m_state.fullscreen ? ", fullscreen" : "");

	// Under gamescope there is no window manager to confirm a fullscreen start;
	// the window was created at the X screen size, so the state stands as set.
	return true;
}

void X11Window::Destroy()
{
	if (!m_dpy)
		return;

	// No events from here on: the program has usually shut down the code its
	// handlers call by the time it destroys the window.
	m_events = nullptr;

	Display* dpy = m_dpy;
	m_present.Detach();   // the GL context goes before the window
	LinuxSystem_SetKeepAwake(dpy, m_win, false);
	// Ungrab, XFixes show, root cursor back, cursors freed - before the window goes
	// and before the display closes.
	m_cursor.Shutdown();
	m_exchange.Shutdown();
	ShutdownInput();   // the input context goes before the display closes
	XFlush(dpy);
	if (m_win)         XDestroyWindow(dpy, m_win);
	if (m_colormap)    XFreeColormap(dpy, m_colormap);
	XCloseDisplay(dpy);

	m_dpy = nullptr;
	m_win = 0;
	m_root = 0;
	m_colormap = 0;
	m_state = WindowState{};
	m_realW = m_realH = 0;
}

void X11Window::ReportEnvironment()
{
	// What are we actually running on? Four builds were spent assuming gamescope
	// because the symptom was reported from a Steam Machine, when the session was
	// in fact Plasma-on-Wayland in Desktop Mode - which is a completely different
	// cursor path. Panel geometry was the only clue, and inferring the
	// environment from the size of a taskbar is not a diagnostic.
	int evb = 0, erb = 0;
	const bool xwayland = XQueryExtension(m_dpy, "XWAYLAND", &evb, &erb, &erb);
	if (m_sessionLogged) {
		// A Wayland attempt came first and logged the session line; the one thing
		// only this backend knows is what kind of X server it landed on.
		WLOG_INFO("LinuxWindow: display server = %s",
		          xwayland ? "XWayland (cursor is the compositor's)" : "native X11");
		return;
	}
	const char* sessionType = getenv("XDG_SESSION_TYPE");
	const char* desktop     = getenv("XDG_CURRENT_DESKTOP");
	WLOG_INFO("LinuxWindow: display server = %s, XDG_SESSION_TYPE=%s, "
	          "XDG_CURRENT_DESKTOP=%s, WAYLAND_DISPLAY=%s",
	          xwayland ? "XWayland (cursor is the compositor's)" : "native X11",
	          sessionType ? sessionType : "(unset)",
	          desktop     ? desktop     : "(unset)",
	          getenv("WAYLAND_DISPLAY") ? getenv("WAYLAND_DISPLAY") : "(unset)");
}

// X11 has no per-monitor DPI API. Xft.dpi in the resource database is what
// desktop environments actually set, so read that and fall back to 1.0.
void X11Window::ReadDpiScale()
{
	m_state.dpiScale = 1.0f;
	if (char* rm = XResourceManagerString(m_dpy)) {
		XrmInitialize();
		if (XrmDatabase db = XrmGetStringDatabase(rm)) {
			char* type = nullptr;
			XrmValue val{};
			if (XrmGetResource(db, "Xft.dpi", "Xft.Dpi", &type, &val) && val.addr) {
				float dpi = static_cast<float>(atof(val.addr));
				if (dpi > 0.0f) m_state.dpiScale = dpi / 96.0f;
			}
			XrmDestroyDatabase(db);
		}
	}
}

void X11Window::StoreTitle(const std::string& utf8)
{
	if (!m_dpy || !m_win)
		return;
	// _NET_WM_NAME is the UTF-8 title modern window managers show; the legacy
	// WM_NAME is set for those that do not read it.
	XChangeProperty(m_dpy, m_win, m_atoms.netWmName, m_atoms.utf8String, 8, PropModeReplace,
	                reinterpret_cast<const unsigned char*>(utf8.c_str()), static_cast<int>(utf8.size()));
	// WM_NAME is NOT UTF-8: XStoreName declares its bytes Latin-1 (type STRING),
	// so a UTF-8 title handed to it shows as "TÃ«st âœ“" in every window manager
	// and tool that reads WM_NAME. Convert: Latin-1 titles become STRING, anything
	// wider COMPOUND_TEXT. Where the conversion is not available (no locale
	// support), WM_NAME gets the title with '?' for each non-ASCII character
	// rather than mis-labelled bytes.
	{
		char* list[1] = { const_cast<char*>(utf8.c_str()) };
		XTextProperty prop{};
		if (Xutf8TextListToTextProperty(m_dpy, list, 1, XStdICCTextStyle, &prop) >= Success && prop.value) {
			XSetWMName(m_dpy, m_win, &prop);
			XFree(prop.value);
		} else {
			std::string ascii;
			for (size_t i = 0; i < utf8.size(); ++i) {
				const unsigned char c = static_cast<unsigned char>(utf8[i]);
				if (c < 0x80) ascii += static_cast<char>(c);
				else if ((c & 0xC0) != 0x80) ascii += '?';   // one '?' per character, not per byte
			}
			XStoreName(m_dpy, m_win, ascii.c_str());
		}
	}
	XFlush(m_dpy);
}

void X11Window::SetTitle(const char* utf8)
{
	m_config.title = utf8 ? utf8 : "";
	StoreTitle(m_config.title);
}

void X11Window::ReportMapState(const char* when)
{
	XWindowAttributes wa{};
	if (XGetWindowAttributes(m_dpy, m_win, &wa))
		WLOG_INFO("LinuxWindow: window is now IsViewable (%dx%d at %d,%d) %s",
		          wa.width, wa.height, wa.x, wa.y, when);
}

// The outer rect of the window in its windowed form: where the client sits on
// the screen, grown by the frame the window manager reports.
void X11Window::UpdateWindowedRect()
{
	if (!m_dpy || !m_win || m_state.fullscreen || m_state.minimized)
		return;
	int rx = 0, ry = 0;
	Window child = None;
	if (!XTranslateCoordinates(m_dpy, m_win, m_root, 0, 0, &rx, &ry, &child))
		return;

	long left = 0, right = 0, top = 0, bottom = 0;
	Atom type = None; int format = 0;
	unsigned long n = 0, after = 0;
	unsigned char* data = nullptr;
	if (XGetWindowProperty(m_dpy, m_win, m_atoms.netFrameExtents, 0, 4, False, XA_CARDINAL,
	                       &type, &format, &n, &after, &data) == Success && data) {
		if (type == XA_CARDINAL && format == 32 && n >= 4) {
			const long* e = reinterpret_cast<const long*>(data);
			left = e[0]; right = e[1]; top = e[2]; bottom = e[3];
		}
		XFree(data);
	}
	m_state.windowedRect = SysRect{ static_cast<int>(rx - left), static_cast<int>(ry - top),
	                                static_cast<int>(rx + m_realW + right), static_cast<int>(ry + m_realH + bottom) };
}

// The placement before the window is mapped had to guess the frame (a title bar
// allowance); the first _NET_FRAME_EXTENTS says what it really is. Move the
// window ONCE so the frame, not the client, is what is centered in the work area.
//
// Not when it would fight someone: only a windowed start, only if the window is
// still where and what we made it (a window manager that placed it elsewhere, or
// a user who moved or resized it, is left alone), and only if the move is not
// zero. One shot: the flag is cleared whatever the outcome.
void X11Window::CorrectFrameExtents()
{
	if (!m_extentsPending || m_state.fullscreen || m_state.minimized)
		return;

	// Some window managers (Weston's XWM) set the extents before the window has
	// a position: not viewable yet means not ours to judge, try again at the next
	// ConfigureNotify. From here on the correction is one shot.
	XWindowAttributes wa{};
	if (!XGetWindowAttributes(m_dpy, m_win, &wa) || wa.map_state != IsViewable)
		return;
	m_extentsPending = false;

	long ext[4] = { 0, 0, 0, 0 };
	Atom type = None; int format = 0;
	unsigned long n = 0, after = 0;
	unsigned char* data = nullptr;
	bool have = false;
	if (XGetWindowProperty(m_dpy, m_win, m_atoms.netFrameExtents, 0, 4, False, XA_CARDINAL,
	                       &type, &format, &n, &after, &data) == Success && data) {
		if (type == XA_CARDINAL && format == 32 && n >= 4) {
			const long* e = reinterpret_cast<const long*>(data);
			for (int i = 0; i < 4; ++i) ext[i] = e[i];
			have = true;
		}
		XFree(data);
	}
	int rx = 0, ry = 0;
	Window child = None;
	if (!have) {
		m_extentsPending = true;   // no extents yet: wait for the property
		return;
	}
	if (!XTranslateCoordinates(m_dpy, m_win, m_root, 0, 0, &rx, &ry, &child))
		return;

	// Weston's XWM reports a mapped window at -32768,-32768 until it has placed it.
	if (rx <= -30000 || ry <= -30000) {
		m_extentsPending = true;
		return;
	}
	const int frameX = rx - static_cast<int>(ext[0]);
	const int frameY = ry - static_cast<int>(ext[2]);
	if (m_realW != m_extentsW || m_realH != m_extentsH || frameX != m_extentsX || frameY != m_extentsY) {
		WLOG_INFO("LinuxWindow: frame extents arrived but the window is not where it was placed "
		          "(frame at %d,%d, asked %d,%d, %dx%d): not moving it", frameX, frameY, m_extentsX, m_extentsY,
		          m_realW, m_realH);
		return;
	}

	const winlayout::FrameSize frame{ static_cast<int>(ext[0] + ext[1]), static_cast<int>(ext[2] + ext[3]) };
	const SysRect outer = winlayout::ClassicWindowRect(m_extentsW, m_extentsH, frame, m_extentsWork,
	                                                   m_config.center || m_config.fitAspectToWorkArea);
	if (outer.left == frameX && outer.top == frameY)
		return;
	WLOG_INFO("LinuxWindow: frame extents %ld,%ld,%ld,%ld: moving the frame from %d,%d to %d,%d",
	          ext[0], ext[1], ext[2], ext[3], frameX, frameY, outer.left, outer.top);
	XMoveWindow(m_dpy, m_win, outer.left, outer.top);
	XFlush(m_dpy);
}

// Reads the window's own _NET_WM_STATE: the window manager's word on whether it
// is fullscreen or minimized (hidden).
void X11Window::ReadWmState()
{
	bool fullscreen = false, hidden = false;
	Atom type = None; int format = 0;
	unsigned long n = 0, after = 0;
	unsigned char* data = nullptr;
	if (XGetWindowProperty(m_dpy, m_win, m_atoms.netWmState, 0, 64, False, XA_ATOM,
	                       &type, &format, &n, &after, &data) == Success && data) {
		if (type == XA_ATOM && format == 32) {
			const long* atoms = reinterpret_cast<const long*>(data);
			for (unsigned long i = 0; i < n; ++i) {
				if (static_cast<Atom>(atoms[i]) == m_atoms.netWmStateFullscreen) fullscreen = true;
				if (static_cast<Atom>(atoms[i]) == m_atoms.netWmStateHidden) hidden = true;
			}
		}
		XFree(data);
	}

	if (fullscreen != m_state.fullscreen) {
		// Fullscreen changed by the window manager, or by us and now confirmed.
		if (!fullscreen)
			UpdateWindowedRect();
		m_state.fullscreen = fullscreen;
		if (!fullscreen && m_restoreMoved) {
			// The window was nudged onto its monitor for the fullscreen; put it
			// back where it was, in case the window manager kept the nudge.
			m_restoreMoved = false;
			XMoveWindow(m_dpy, m_win, m_restoreX, m_restoreY);
		}
		WLOG_INFO("LinuxWindow: window manager reports fullscreen %s", fullscreen ? "on" : "off");
	}
	SetMinimized(hidden);
}

// The contract reports 0 x 0 while minimized, and tells the program the size
// again on restore (as WM_SIZE does on Win32).
void X11Window::SetMinimized(bool minimized)
{
	if (minimized == m_state.minimized)
		return;
	m_state.minimized = minimized;
	if (minimized) {
		m_state.clientWidth = 0;
		m_state.clientHeight = 0;
	} else {
		m_state.clientWidth = m_realW;
		m_state.clientHeight = m_realH;
		if (m_realW > 0 && m_realH > 0)
			Events().OnResize(m_realW, m_realH);
	}
}

// ConfigureNotify also fires for pure MOVES, so only a real size change is
// reported: the program's resize hook is not free.
void X11Window::HandleConfigure(int w, int h)
{
	const bool sizeChanged = (w != m_realW) || (h != m_realH);
	m_realW = w;
	m_realH = h;
	if (m_extentsPending && !sizeChanged)
		CorrectFrameExtents();   // the retry for a window that was not viewable when the extents came
	if (!m_state.fullscreen)
		UpdateWindowedRect();
	if (!sizeChanged)
		return;
	// Someone resized the window: the placement estimate is no longer ours to fix.
	if (m_extentsPending && (w != m_extentsW || h != m_extentsH))
		m_extentsPending = false;
	if (m_configureLogCount < 4) {
		++m_configureLogCount;
		WLOG_INFO("LinuxWindow: resized to %dx%d", w, h);
	}
	if (m_state.minimized)
		return;
	m_state.clientWidth = w;
	m_state.clientHeight = h;
	if (w > 0 && h > 0)
		Events().OnResize(w, h);
}

bool X11Window::PumpEvents()
{
	if (!m_dpy)
		return false;
	Display* dpy = m_dpy;

	// One-shot: report the map state once the WM has had a chance to respond.
	// XMapWindow is asynchronous with respect to the WINDOW MANAGER (XSync only
	// waits for our own requests), so checking immediately after mapping can
	// legitimately still read IsUnmapped.
	if (!m_reportedViewable) {
		XWindowAttributes wa{};
		if (XGetWindowAttributes(dpy, m_win, &wa) && wa.map_state == IsViewable) {
			m_reportedViewable = true;
			ReportMapState("");
		}
	}

	while (XPending(dpy)) {
		XEvent ev;
		XNextEvent(dpy, &ev);

		// XInput2 raw motion arrives as a generic event with a cookie.
		if (ev.type == GenericEvent) {
			HandleGeneric(ev);
			continue;
		}
		// The input method sees every event first (compose and dead keys, its own
		// focus tracking); one it consumed goes no further.
		if (m_text.Filter(&ev))
			continue;
		if (m_exchange.HandleEvent(ev))
			continue;

		switch (ev.type) {
		case KeyPress:
		case KeyRelease:
			HandleKey(ev, ev.type == KeyPress);
			break;

		case MotionNotify:
			HandleMotion(ev);
			break;

		case ButtonRelease:
			HandleButton(ev, false);
			break;

		case MappingNotify:
			if (ev.xmapping.request == MappingKeyboard || ev.xmapping.request == MappingModifier)
				XRefreshKeyboardMapping(&ev.xmapping);
			break;

		case LeaveNotify:
			HandleCrossing(ev);
			break;

		case ConfigureNotify:
			if (ev.xconfigure.window == m_win)
				HandleConfigure(ev.xconfigure.width, ev.xconfigure.height);
			break;

		case MapNotify:
			// The extents can arrive before the window is on screen; the map is the
			// moment the correction can first be judged.
			if (ev.xmap.window == m_win && m_extentsPending)
				CorrectFrameExtents();
			break;

		case PropertyNotify:
			if (ev.xproperty.window != m_win)
				break;
			if (ev.xproperty.atom == m_atoms.netWmState)
				ReadWmState();
			else if (ev.xproperty.atom == m_atoms.netFrameExtents) {
				CorrectFrameExtents();
				UpdateWindowedRect();
			}
			break;

		case EnterNotify:
			// The first moment a Wayland compositor will accept a cursor change for
			// this surface; the cursor unit re-sends unconditionally.
			if (ev.xcrossing.window == m_win)
				m_cursor.OnEnter();
			HandleCrossing(ev);
			break;

		case ButtonPress:
			// Clicking back into the window asks for confinement back when it is
			// enabled and was lost, mirroring Win32. Left and right only: the
			// middle button and the wheel (buttons 4/5) must not. A click never
			// turns confinement on. The window's own use of the click stays here
			// and the click is still delivered to the program.
			if (ev.xbutton.window == m_win &&
			    (ev.xbutton.button == Button1 || ev.xbutton.button == Button3)) {
				if (m_clickLogCount < 4) {
					++m_clickLogCount;
					WLOG_INFO("LinuxWindow: click in the window (grab held=%d)", m_cursor.GrabHeld() ? 1 : 0);
				}
				m_cursor.OnClick();
			}
			HandleButton(ev, true);
			break;

		case FocusIn:
		case FocusOut:
		{
			// A focus event produced by the window's OWN pointer grab (mode
			// NotifyGrab on the way in, NotifyUngrab on the way out) is not a focus
			// change: taking the grab would otherwise un-focus the window and drop
			// the grab it just took.
			if (ev.xfocus.mode == NotifyGrab || ev.xfocus.mode == NotifyUngrab)
				break;
			const bool focused = (ev.type == FocusIn);
			// Logged for the first few only, so a compositor that withholds focus
			// until the pointer moves shows up in the log without flooding it.
			if (m_focusLogCount < 4) {
				++m_focusLogCount;
				WLOG_INFO("LinuxWindow: %s", focused ? "FocusIn" : "FocusOut");
			}
			// Focus gained re-requests confinement and hides again; focus lost
			// drops the grab and shows a hidden cursor, so the desktop never loses
			// its pointer over our window (a grab held while unfocused confines the
			// pointer for the WHOLE desktop, much harder to escape than a window).
			m_cursor.SetFocused(focused);
			SyncCursorState();
			if (m_config.keepAwakeWhileActive)
				LinuxSystem_SetKeepAwake(dpy, m_win, focused);
			if (focused) {
				m_text.FocusGained();
			} else {
				m_text.FocusLost();
				// Before OnFocusChanged(false): the program sees every key and
				// button it was told is down released first, so nothing sticks.
				ReleaseHeldInput();
			}
			if (focused != m_state.focused) {
				m_state.focused = focused;
				Events().OnFocusChanged(focused);
			}
			break;
		}

		case ClientMessage:
			if (ev.xclient.message_type != m_atoms.wmProtocols)
				break;
			if (static_cast<Atom>(ev.xclient.data.l[0]) == m_atoms.wmDeleteWindow) {
				WLOG_INFO("LinuxWindow: WM_DELETE_WINDOW");
				// The program may refuse (it is showing its own confirmation).
				if (Events().OnCloseRequested()) {
					WLOG_INFO("LinuxWindow: close allowed - quitting");
					RequestQuit(0);
				}
			} else if (static_cast<Atom>(ev.xclient.data.l[0]) == m_atoms.netWmPing) {
				// The WM asks whether we are alive; answer by sending the same
				// message on to the root window.
				XEvent reply = ev;
				reply.xclient.window = m_root;
				XSendEvent(dpy, m_root, False, SubstructureNotifyMask | SubstructureRedirectMask, &reply);
			}
			break;

		default:
			break;
		}
	}

	// The tail of the pump: a grab that was asked for and could not be taken, and
	// the capture priming, both counted in VIEWABLE frames. The map state is asked
	// of the server only while there is such work.
	if (m_cursor.NeedsViewableFrame()) {
		XWindowAttributes wa{};
		if (XGetWindowAttributes(dpy, m_win, &wa) && wa.map_state == IsViewable)
			m_cursor.OnViewableFrame(wa.width, wa.height);
	}
	SyncCursorState();

	return !m_quit;
}

void X11Window::RequestQuit(int exitCode)
{
	// Flagged, never lost: the flag is what PumpEvents answers with.
	m_exitCode = exitCode;
	m_quit = true;
}

void X11Window::SetFullscreen(bool fullscreen)
{
	if (m_dpy && m_state.fullscreen != fullscreen)
		ApplyFullscreen(fullscreen);
}

void X11Window::ToggleBorderlessFullscreen()
{
	if (m_dpy)
		ApplyFullscreen(!m_state.fullscreen);
}

void X11Window::ApplyFullscreen(bool fullscreen)
{
	Display* dpy = m_dpy;

	// The windowed rect is read while the window is still windowed.
	if (fullscreen)
		UpdateWindowedRect();

	// Published at once, as on Win32; PropertyNotify confirms it (or corrects it).
	m_state.fullscreen = fullscreen;

	// EWMH, not override-redirect. Override-redirect bypasses the window
	// manager entirely: it breaks alt-tab, ignores multi-monitor layout, and
	// misbehaves under compositors including gamescope. _NET_WM_STATE is what
	// the WM is there to handle.
	XEvent ev{};
	ev.type                 = ClientMessage;
	ev.xclient.window       = m_win;
	ev.xclient.message_type = m_atoms.netWmState;
	ev.xclient.format       = 32;
	ev.xclient.data.l[0]    = fullscreen ? 1 : 0;   // _NET_WM_STATE_ADD/REMOVE
	ev.xclient.data.l[1]    = static_cast<long>(m_atoms.netWmStateFullscreen);
	ev.xclient.data.l[2]    = 0;
	ev.xclient.data.l[3]    = 1;                    // source: application

	// The compositor is asked to step aside while the window covers the screen.
	X11_SetBypassCompositor(dpy, m_win, fullscreen);

	// The size hints follow the state: a fixed-size window has its maximum lifted
	// while fullscreen (some window managers refuse otherwise) and gets it back
	// on the way out.
	X11_ApplyNormalHints(dpy, m_win, m_config, m_hintX, m_hintY, m_fixedW, m_fixedH, fullscreen);

	// Fullscreen on a monitor: the window is moved into that monitor (the one
	// holding its center) before the state is added, because the window manager
	// fullscreens a window on the monitor it is on.
	if (fullscreen && !RunningUnderGamescope())
		MoveOntoItsMonitor();

	// gamescope (SteamOS game mode) has no EWMH window manager: it ignores the
	// fullscreen state and scales whatever size the window has to the output,
	// so a 640x480 window was stretched to 1080p and every pixel was blurred.
	// Size the window to the X screen ourselves - under gamescope that is the
	// game resolution. Only there: on a desktop the X screen spans every
	// monitor, and the window flashed across all of them before the WM fixed it.
	const bool gamescope = RunningUnderGamescope();
	const int sw = DisplayWidth(dpy, m_screen);
	const int sh = DisplayHeight(dpy, m_screen);
	if (fullscreen && gamescope) {
		m_windowedW = m_realW;
		m_windowedH = m_realH;
		XMoveResizeWindow(dpy, m_win, 0, 0, static_cast<unsigned>(sw), static_cast<unsigned>(sh));
	}

	XSendEvent(dpy, m_root, False, SubstructureNotifyMask | SubstructureRedirectMask, &ev);

	if (!fullscreen && m_windowedW > 0 && m_windowedH > 0) {
		XResizeWindow(dpy, m_win, static_cast<unsigned>(m_windowedW), static_cast<unsigned>(m_windowedH));
		m_windowedW = m_windowedH = 0;
	}
	XFlush(dpy);

	WLOG_INFO("LinuxWindow: fullscreen %s (X screen %dx%d%s)",
	          fullscreen ? "on" : "off", sw, sh, gamescope ? ", gamescope" : "");
}

// Moves the window the least needed to lie inside the monitor holding its center,
// and remembers where it was so leaving fullscreen can put it back.
void X11Window::MoveOntoItsMonitor()
{
	int rx = 0, ry = 0;
	Window child = None;
	if (!XTranslateCoordinates(m_dpy, m_win, m_root, 0, 0, &rx, &ry, &child))
		return;
	const std::vector<LinuxMonitor> monitors = X11_ListMonitors(m_dpy, X11Libs_Get(m_dpy));
	const int i = X11_MonitorAt(monitors, rx + m_realW / 2, ry + m_realH / 2);
	if (i < 0)
		return;
	const SysRect& r = monitors[static_cast<size_t>(i)].rect;
	int nx = rx, ny = ry;
	if (nx + m_realW > r.right)  nx = r.right - m_realW;
	if (ny + m_realH > r.bottom) ny = r.bottom - m_realH;
	if (nx < r.left) nx = r.left;
	if (ny < r.top)  ny = r.top;
	if (nx == rx && ny == ry)
		return;
	// XMoveWindow places the FRAME (NorthWest gravity), like the placement at
	// Create; the offset between client and frame carries over.
	const int offX = rx - m_state.windowedRect.left;
	const int offY = ry - m_state.windowedRect.top;
	m_restoreX = m_state.windowedRect.left;
	m_restoreY = m_state.windowedRect.top;
	m_restoreMoved = true;
	XMoveWindow(m_dpy, m_win, nx - offX, ny - offY);
	WLOG_INFO("LinuxWindow: moved onto monitor %d (%d,%d -> %d,%d) for the fullscreen", i + 1, rx, ry, nx, ny);
}

// WindowState::cursorClipped is what the server has granted: the grab is held.
void X11Window::SyncCursorState()
{
	m_state.cursorClipped = m_cursor.GrabHeld();
}

void X11Window::SetCursorVisible(bool visible)
{
	if (!m_dpy)
		return;
	m_cursor.SetVisible(visible);
	SyncCursorState();
}

// Visibility does not depend on this: hide and confine are separate states.
void X11Window::EnableCursorClip(bool enable)
{
	if (!m_dpy)
		return;
	m_cursor.SetClipEnabled(enable);
	SyncCursorState();
}

void X11Window::ForceCursorClipUpdate()
{
	if (!m_dpy)
		return;
	m_cursor.Reapply();
	SyncCursorState();
}

void X11Window::SetCursorImage(const uint32_t* argb, int w, int h, int hotX, int hotY)
{
	if (!m_dpy)
		return;
	m_cursor.SetImage(argb, w, h, hotX, hotY);
}

bool X11Window::GetClipboardText(std::string& utf8) { return m_exchange.GetText(utf8); }
bool X11Window::SetClipboardText(const std::string& utf8) { return m_exchange.SetText(utf8); }

void X11Window::SetCursorShape(PointerShape shape)
{
	if (!m_dpy)
		return;
	m_cursor.SetShape(shape);
}

void X11Window::SetMousePos(int x, int y)
{
	if (!m_dpy || !m_win)
		return;
	// Window-relative, matching the Win32 side.
	XWarpPointer(m_dpy, None, m_win, 0, 0, 0, 0, x, y);
	XFlush(m_dpy);
}

void X11Window::GetMousePos(int* x, int* y) const
{
	if (x) *x = 0;
	if (y) *y = 0;
	if (!m_dpy || !m_win)
		return;

	Window root = 0, child = 0;
	int rootX = 0, rootY = 0, winX = 0, winY = 0;
	unsigned int mask = 0;

	if (XQueryPointer(m_dpy, m_win, &root, &child, &rootX, &rootY, &winX, &winY, &mask)) {
		if (x) *x = winX;
		if (y) *y = winY;
	}
}

double X11Window::RefreshHz() const
{
	return m_dpy ? X11_WindowRefreshHz(m_dpy, m_win) : 0.0;
}

void X11Window::SetIcon(const uint32_t* argb, int w, int h)
{
	if (m_dpy && m_win)
		X11_SetWindowIcon(m_dpy, m_win, argb, w, h);
}

bool X11Window::RequestClientSize(int w, int h)
{
	if (!m_dpy || !m_win || w <= 0 || h <= 0)
		return false;
	XResizeWindow(m_dpy, m_win, static_cast<unsigned>(w), static_cast<unsigned>(h));
	XFlush(m_dpy);
	return true;
}

void* X11Window::NativeHandle() const
{
	return reinterpret_cast<void*>(m_win);
}
