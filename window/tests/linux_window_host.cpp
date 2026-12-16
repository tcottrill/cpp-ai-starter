// linux_window_host - the Linux window module's self-checking host.
//
// Usage: linux_window_host <scenario> [-x11|-wayland]
// Exit code: 0 pass, 1 fail, 77 skip (ctest SKIP_RETURN_CODE). One line per
// check: "PASS: ..." / "FAIL: ..." / "SKIP: <reason>".
//
// Wayland run (-wayland, ctest wl_*): create, resize, fullscreen, close, gl, vulkan,
// fullscreen-start, cursor, hints. wayland-fallback needs no flag: it points WAYLAND_DISPLAY at
// nothing and expects the X11 window.
// Scenarios: create, resize, fullscreen, close, gl, vulkan, soft-libs, and the
// cursor set: hidden-at-start, hide-show, confine, clip-not-allowed,
// click-does-not-confine, emergency-restore, image, focus-loss. (emergency-child is the
// second process of emergency-restore; ctest does not run it.)
//
// The window module runs on one X connection; the host checks it from the
// server's side through a SECOND connection, so what is verified is what the
// server holds, not what the module believes. Every scenario has a ten second
// overall deadline: a hang prints what was being waited for and exits 1.
//
// This file is not the module: it may use X extension headers and libraries
// (the module itself dlopens them). It has no Vulkan SDK header either; the few
// Vulkan types it needs are declared locally.
#include <X11/Xlib.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/XTest.h>
#include <GL/glx.h>

#include <dlfcn.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <cmath>

#include "display_refresh.h"
#include "linux_private.h"
#include "sys_window.h"
#include "window_keys.h"
#include "x11_libs.h"
#include "x11_monitors.h"

namespace {

using Clock = std::chrono::steady_clock;

constexpr int kDeadlineSeconds = 10;
const char*   g_waiting = "start";          // what the host is waiting for now (for the deadline message)
int           g_failures = 0;

// Display geometry and state of the window under test, seen from the second connection.
Display* g_chk = nullptr;
Window   g_win = 0;

// The input scenarios inject keys and buttons through XTEST on their own third
// connection, used for nothing else. The WSLg desktop is the user's: whatever is
// pressed here is released on every exit path (CloseAll, called by Exit, Skip and
// Fail; and, best effort, the deadline handler).
Display*      g_inj = nullptr;
volatile bool g_injBusy = false;           // inside a call on g_inj: the deadline handler leaves it alone
bool          g_keyDown[256] = {};         // server keycodes the host holds down
bool          g_buttonDown[16] = {};

void ReleaseInjected()
{
	if (!g_inj)
		return;
	g_injBusy = true;
	for (unsigned kc = 0; kc < 256; ++kc)
		if (g_keyDown[kc]) {
			g_keyDown[kc] = false;
			XTestFakeKeyEvent(g_inj, kc, False, 0);
		}
	for (unsigned b = 0; b < 16; ++b)
		if (g_buttonDown[b]) {
			g_buttonDown[b] = false;
			XTestFakeButtonEvent(g_inj, b, False, 0);
		}
	XSync(g_inj, False);
	g_injBusy = false;
}

// ---------------------------------------------------------------------------
// Result printing and exit
// ---------------------------------------------------------------------------
void Say(const char* tag, const char* fmt, ...)
{
	char buf[1024];
	va_list args;
	va_start(args, fmt);
	vsnprintf(buf, sizeof(buf), fmt, args);
	va_end(args);
	std::printf("%s: %s\n", tag, buf);
	std::fflush(stdout);
}

void Check(bool ok, const char* fmt, ...)
{
	char buf[1024];
	va_list args;
	va_start(args, fmt);
	vsnprintf(buf, sizeof(buf), fmt, args);
	va_end(args);
	std::printf("%s: %s\n", ok ? "PASS" : "FAIL", buf);
	std::fflush(stdout);
	if (!ok)
		++g_failures;
}

void CloseAll()
{
	ReleaseInjected();
	if (g_inj) {
		XCloseDisplay(g_inj);
		g_inj = nullptr;
	}
	GetSystemWindow().Destroy();
	if (g_chk) {
		XCloseDisplay(g_chk);
		g_chk = nullptr;
	}
}

[[noreturn]] void Exit(int code)
{
	CloseAll();
	std::fflush(stdout);
	std::exit(code);
}

[[noreturn]] void Skip(const char* fmt, ...)
{
	char buf[1024];
	va_list args;
	va_start(args, fmt);
	vsnprintf(buf, sizeof(buf), fmt, args);
	va_end(args);
	Say("SKIP", "%s", buf);
	Exit(77);
}

[[noreturn]] void Fail(const char* fmt, ...)
{
	char buf[1024];
	va_list args;
	va_start(args, fmt);
	vsnprintf(buf, sizeof(buf), fmt, args);
	va_end(args);
	Say("FAIL", "%s", buf);
	Exit(1);
}

// The deadline of last resort: it fires even when the host is stuck inside a
// blocking call, so it only uses async-signal-safe functions.
void OnAlarmHard(int) { _exit(1); }

void OnAlarm(int)
{
	const char head[] = "FAIL: overall deadline (10 s) passed while waiting for: ";
	if (write(1, head, sizeof(head) - 1)) {}
	if (write(1, g_waiting, std::strlen(g_waiting))) {}
	if (write(1, "\n", 1)) {}
	// Keys and buttons the host holds down must not stay down on the user's desktop.
	// Xlib is not async-signal-safe, so this is best effort: a second alarm ends the
	// process in two seconds if the release call hangs, and nothing is attempted
	// while the main thread is inside a call on the injection connection.
	if (g_inj && !g_injBusy) {
		::signal(SIGALRM, OnAlarmHard);
		alarm(2);
		ReleaseInjected();
	}
	_exit(1);
}

// ---------------------------------------------------------------------------
// Log capture
// ---------------------------------------------------------------------------
std::vector<std::string> g_log;

void LogCallback(int level, const char* message)
{
	g_log.emplace_back(message);
	std::printf("log[%d]: %s\n", level, message);
}

int CountLogLines(const char* a, const char* b = nullptr)
{
	int n = 0;
	for (const std::string& line : g_log)
		if (line.find(a) != std::string::npos && (!b || line.find(b) != std::string::npos))
			++n;
	return n;
}

// ---------------------------------------------------------------------------
// The program's side: what the window told us.
// ---------------------------------------------------------------------------
// One input event the program received, in arrival order. kind: 'D' key down
// (key, flag = repeat), 'U' key up (key), 'T' text unit (key), 'M' move (x, y),
// 'R' relative (a, b), 'B' button (key = PointerButton, flag = pressed, x, y),
// 'W' wheel (a, b), 'H' hover (flag = inside), 'F' focus (flag = focused).
struct InEv {
	char     kind = 0;
	uint32_t key = 0;
	bool     flag = false;
	double   a = 0, b = 0;
	int      x = 0, y = 0;
};

struct HostEvents : IWindowEvents {
	int  resizeCount = 0;
	int  lastW = 0, lastH = 0;
	int  focusEvents = 0;
	int  closeCalls = 0;
	bool closeAnswer = true;
	std::vector<InEv> input;

	InEv& Add(char kind) { input.emplace_back(); input.back().kind = kind; return input.back(); }

	void OnResize(int w, int h) override { ++resizeCount; lastW = w; lastH = h; }
	void OnFocusChanged(bool f) override { ++focusEvents; Add('F').flag = f; }
	bool OnCloseRequested() override { ++closeCalls; return closeAnswer; }

	void OnTextInput(uint32_t unit) override { Add('T').key = unit; }
	bool OnKeyDown(uint32_t k, bool repeat) override { InEv& e = Add('D'); e.key = k; e.flag = repeat; return false; }
	void OnKeyUp(uint32_t k) override { Add('U').key = k; }
	void OnPointerMove(int x, int y) override { InEv& e = Add('M'); e.x = x; e.y = y; }
	void OnPointerRelative(double dx, double dy) override { InEv& e = Add('R'); e.a = dx; e.b = dy; }
	void OnPointerButton(PointerButton b, bool pressed, int x, int y) override
	{ InEv& e = Add('B'); e.key = static_cast<uint32_t>(b); e.flag = pressed; e.x = x; e.y = y; }
	void OnPointerWheel(double dx, double dy) override { InEv& e = Add('W'); e.a = dx; e.b = dy; }
	void OnPointerHover(bool inside) override { Add('H').flag = inside; }
};
HostEvents g_events;

// ---------------------------------------------------------------------------
// Waiting
// ---------------------------------------------------------------------------
void Sleep10ms() { std::this_thread::sleep_for(std::chrono::milliseconds(10)); }

// Pumps the window until pred() holds. The alarm handles a hang; this handles
// a condition that never comes true.
template <class Pred>
void WaitFor(const char* what, Pred pred, int ms = 5000)
{
	g_waiting = what;
	const auto end = Clock::now() + std::chrono::milliseconds(ms);
	while (!pred()) {
		if (Clock::now() > end)
			Fail("timed out waiting for: %s", what);
		GetSystemWindow().PumpEvents();
		Sleep10ms();
	}
	g_waiting = "(between waits)";
}

void PumpFor(int ms)
{
	g_waiting = "settling";
	const auto end = Clock::now() + std::chrono::milliseconds(ms);
	while (Clock::now() < end) {
		GetSystemWindow().PumpEvents();
		Sleep10ms();
	}
	g_waiting = "(between waits)";
}

// ---------------------------------------------------------------------------
// The server's view, through the second connection
// ---------------------------------------------------------------------------
bool Geometry(int* w, int* h)
{
	Window root;
	int x, y;
	unsigned bw, depth, uw = 0, uh = 0;
	XSync(g_chk, False);
	if (!XGetGeometry(g_chk, g_win, &root, &x, &y, &uw, &uh, &bw, &depth))
		return false;
	*w = static_cast<int>(uw);
	*h = static_cast<int>(uh);
	return true;
}

bool Viewable()
{
	XWindowAttributes wa{};
	XSync(g_chk, False);
	return XGetWindowAttributes(g_chk, g_win, &wa) && wa.map_state == IsViewable;
}

// The atoms in a window property of type ATOM or the root's _NET_SUPPORTED.
bool AtomListHas(Window w, const char* property, const char* atomName)
{
	const Atom prop = XInternAtom(g_chk, property, False);
	const Atom want = XInternAtom(g_chk, atomName, False);
	Atom type = None;
	int format = 0;
	unsigned long n = 0, after = 0;
	unsigned char* data = nullptr;
	bool found = false;
	XSync(g_chk, False);
	if (XGetWindowProperty(g_chk, w, prop, 0, 1024, False, XA_ATOM, &type, &format, &n, &after, &data) == Success && data) {
		if (type == XA_ATOM && format == 32) {
			const long* atoms = reinterpret_cast<const long*>(data);
			for (unsigned long i = 0; i < n; ++i)
				if (static_cast<Atom>(atoms[i]) == want)
					found = true;
		}
		XFree(data);
	}
	return found;
}

bool ServerFullscreen() { return AtomListHas(g_win, "_NET_WM_STATE", "_NET_WM_STATE_FULLSCREEN"); }

std::string Utf8Property(const char* property)
{
	const Atom prop = XInternAtom(g_chk, property, False);
	const Atom utf8 = XInternAtom(g_chk, "UTF8_STRING", False);
	Atom type = None;
	int format = 0;
	unsigned long n = 0, after = 0;
	unsigned char* data = nullptr;
	std::string out;
	XSync(g_chk, False);
	if (XGetWindowProperty(g_chk, g_win, prop, 0, 1024, False, utf8, &type, &format, &n, &after, &data) == Success && data) {
		if (type == utf8 && format == 8)
			out.assign(reinterpret_cast<const char*>(data), n);
		XFree(data);
	}
	return out;
}

// ---------------------------------------------------------------------------
// Setup common to the scenarios
// ---------------------------------------------------------------------------
const char* kTitle = "T\xC3\xABst \xE2\x9C\x93";   // "Tëst ✓" in UTF-8
const char* kClass = "SharedWindowHost";
constexpr int kReqW = 640, kReqH = 400;

WindowConfig BaseConfig()
{
	WindowConfig c;
	c.title = kTitle;
	c.nativeClassName = kClass;
	c.clientWidth = kReqW;
	c.clientHeight = kReqH;
	c.lockAspect = false;
	c.cursorClip = false;
	c.keepAwakeWhileActive = false;
	return c;
}

// Creates the window, opens the second connection, waits for it to be on screen
// and lets the window manager finish with it.
void OpenWindow(const WindowConfig& cfg)
{
	Window_SetLogCallback(LogCallback);

	g_waiting = "Create";
	if (!GetSystemWindow().Create(cfg, &g_events))
		Fail("ISystemWindow::Create returned false");
	Check(LinuxWindow_ActiveBackend() == LinuxBackend::X11, "active backend is X11");

	g_chk = XOpenDisplay(nullptr);
	if (!g_chk)
		Fail("the host's own second X connection failed");
	g_win = static_cast<Window>(LinuxWindow_X11Window());
	Check(g_win != 0, "LinuxWindow_X11Window() returned a window id");
	Check(GetSystemWindow().NativeHandle() == reinterpret_cast<void*>(g_win), "NativeHandle() is the X11 Window id");

	WaitFor("window to become viewable on the server", [] { return Viewable(); });
	PumpFor(400);   // the window manager may still be placing and reparenting it
}

// ---------------------------------------------------------------------------
// Scenarios
// ---------------------------------------------------------------------------
void CheckLibLines()
{
	// One line per group, "available" or "not available".
	const char* groups[] = { "XFixes", "XTEST", "XRandR", "XInput2", "Xcursor", "XScreenSaver" };
	for (const char* g : groups) {
		const int n = CountLogLines("X11Libs: ", g);
		Check(n == 1, "exactly one X11Libs log line for %s (got %d)", g, n);
	}
}

void ScenarioCreate()
{
	OpenWindow(BaseConfig());
	ISystemWindow& win = GetSystemWindow();

	Check(Viewable(), "window is viewable");

	int w = 0, h = 0;
	Check(Geometry(&w, &h), "server answers the window geometry");
	Check(w == kReqW && h == kReqH, "server client size %dx%d equals the request %dx%d", w, h, kReqW, kReqH);
	Check(win.ClientWidth() == kReqW && win.ClientHeight() == kReqH,
	      "ClientWidth/Height %dx%d equals the request", win.ClientWidth(), win.ClientHeight());
	Check(win.State().clientWidth == kReqW && win.State().clientHeight == kReqH, "State() client size equals the request");
	Check(g_events.resizeCount == 0, "no OnResize for a window that got the size it asked for (got %d)", g_events.resizeCount);
	Check(!win.State().fullscreen && !win.State().minimized, "State() is windowed and not minimized");
	Check(win.DpiScale() > 0.0f, "DpiScale() is positive (%.2f)", win.DpiScale());

	const std::string name = Utf8Property("_NET_WM_NAME");
	Check(name == kTitle, "_NET_WM_NAME is the UTF-8 title (got \"%s\")", name.c_str());

	// The legacy WM_NAME, read the way a window manager reads it: decoded by its
	// declared type. UTF-8 bytes stored as Latin-1 STRING decode to "TÃ«st âœ“".
	{
		XTextProperty prop{};
		std::string legacy = "<none>";
		const char* typeName = "";
		char* typeAtom = nullptr;
		if (XGetWMName(g_chk, g_win, &prop) && prop.value) {
			typeAtom = XGetAtomName(g_chk, prop.encoding);
			typeName = typeAtom ? typeAtom : "";
			char** list = nullptr;
			int n = 0;
			if (Xutf8TextPropertyToTextList(g_chk, &prop, &list, &n) >= Success && n > 0 && list)
				legacy = list[0];
			if (list) XFreeStringList(list);
			XFree(prop.value);
		}
		Check(legacy == kTitle, "WM_NAME decodes to the title (type %s, got \"%s\")", typeName, legacy.c_str());
		if (typeAtom) XFree(typeAtom);
	}

	XClassHint ch{};
	const bool haveClass = XGetClassHint(g_chk, g_win, &ch) != 0;
	Check(haveClass, "WM_CLASS is set");
	if (haveClass) {
		Check(ch.res_name && std::strcmp(ch.res_name, kClass) == 0 && ch.res_class && std::strcmp(ch.res_class, kClass) == 0,
		      "WM_CLASS is \"%s\", \"%s\"", ch.res_name ? ch.res_name : "?", ch.res_class ? ch.res_class : "?");
		if (ch.res_name) XFree(ch.res_name);
		if (ch.res_class) XFree(ch.res_class);
	}

	{
		const Atom pidAtom = XInternAtom(g_chk, "_NET_WM_PID", False);
		Atom type = None; int format = 0; unsigned long n = 0, after = 0; unsigned char* data = nullptr;
		long pid = -1;
		if (XGetWindowProperty(g_chk, g_win, pidAtom, 0, 1, False, XA_CARDINAL, &type, &format, &n, &after, &data) == Success && data) {
			if (type == XA_CARDINAL && format == 32 && n == 1) pid = *reinterpret_cast<long*>(data);
			XFree(data);
		}
		Check(pid == static_cast<long>(getpid()), "_NET_WM_PID is this process (%ld)", pid);
	}

	// The WM_PROTOCOLS list must carry WM_DELETE_WINDOW or the close scenario is moot.
	{
		Atom* protocols = nullptr; int count = 0; bool hasDelete = false;
		if (XGetWMProtocols(g_chk, g_win, &protocols, &count)) {
			const Atom del = XInternAtom(g_chk, "WM_DELETE_WINDOW", False);
			for (int i = 0; i < count; ++i) if (protocols[i] == del) hasDelete = true;
			XFree(protocols);
		}
		Check(hasDelete, "WM_PROTOCOLS has WM_DELETE_WINDOW");
	}

	Check(win.Presentation() != nullptr, "Presentation() is available");

	// The module's dlopen groups against what the server has.
	CheckLibLines();
	// With the libraries switched off the module is meant to disagree with the server.
	if (!getenv("SHARED_WINDOW_NO_DLOPEN")) {
		int ev = 0, er = 0, maj = 0, min = 0;
		const bool serverFixes = XFixesQueryExtension(g_chk, &ev, &er) != 0;
		const bool serverTest = XTestQueryExtension(g_chk, &ev, &er, &maj, &min) != 0;
		const bool loggedFixes = CountLogLines("X11Libs: XFixes", " available") == 1 && CountLogLines("X11Libs: XFixes", "not available") == 0;
		const bool loggedTest = CountLogLines("X11Libs: XTEST", " available") == 1 && CountLogLines("X11Libs: XTEST", "not available") == 0;
		Check(serverFixes == loggedFixes, "XFixes: server has it = %d, module logged available = %d", serverFixes, loggedFixes);
		Check(serverTest == loggedTest, "XTEST: server has it = %d, module logged available = %d", serverTest, loggedTest);
	}
}

void ScenarioResize()
{
	OpenWindow(BaseConfig());
	ISystemWindow& win = GetSystemWindow();
	const int baseline = g_events.resizeCount;

	const int newW = 800, newH = 500;
	XResizeWindow(g_chk, g_win, newW, newH);
	XSync(g_chk, False);

	WaitFor("OnResize with the new size", [&] { return g_events.resizeCount > baseline && g_events.lastW == newW && g_events.lastH == newH; });
	PumpFor(400);

	Check(g_events.resizeCount == baseline + 1, "exactly one OnResize (got %d)", g_events.resizeCount - baseline);
	Check(g_events.lastW == newW && g_events.lastH == newH, "OnResize carried %dx%d", g_events.lastW, g_events.lastH);
	Check(win.State().clientWidth == newW && win.State().clientHeight == newH, "State() is %dx%d", win.State().clientWidth, win.State().clientHeight);
	Check(win.ClientWidth() == newW && win.ClientHeight() == newH, "ClientWidth/Height are %dx%d", win.ClientWidth(), win.ClientHeight());
	int w = 0, h = 0;
	const bool haveGeometry = Geometry(&w, &h);
	Check(haveGeometry && w == newW && h == newH, "the server agrees (%dx%d)", w, h);

	// A pure move is not a resize.
	const int before = g_events.resizeCount;
	XMoveWindow(g_chk, g_win, 40, 40);
	XSync(g_chk, False);
	PumpFor(400);
	Check(g_events.resizeCount == before, "a move alone sends no OnResize");
}

void ScenarioFullscreen()
{
	OpenWindow(BaseConfig());
	ISystemWindow& win = GetSystemWindow();

	const Window root = DefaultRootWindow(g_chk);
	if (!AtomListHas(root, "_NET_SUPPORTED", "_NET_WM_STATE_FULLSCREEN"))
		Skip("the window manager does not list _NET_WM_STATE_FULLSCREEN in _NET_SUPPORTED (no EWMH fullscreen to test)");

	int winW = 0, winH = 0;
	Geometry(&winW, &winH);
	Check(winW == kReqW && winH == kReqH, "windowed size before the toggle is %dx%d", winW, winH);

	win.SetFullscreen(true);
	Check(win.State().fullscreen, "State().fullscreen true right after SetFullscreen(true)");
	WaitFor("_NET_WM_STATE to contain FULLSCREEN on the server", [] { return ServerFullscreen(); });
	WaitFor("the window to grow beyond its windowed size", [&] {
		return win.State().clientWidth > winW || win.State().clientHeight > winH; });
	Check(win.State().fullscreen, "State().fullscreen is still true");
	int fw = 0, fh = 0;
	Geometry(&fw, &fh);
	Check(win.State().clientWidth == fw && win.State().clientHeight == fh, "State() client %dx%d matches the server %dx%d", win.State().clientWidth, win.State().clientHeight, fw, fh);

	win.SetFullscreen(false);
	Check(!win.State().fullscreen, "State().fullscreen false right after SetFullscreen(false)");
	WaitFor("_NET_WM_STATE to drop FULLSCREEN on the server", [] { return !ServerFullscreen(); });
	WaitFor("the windowed size to come back", [&] {
		return win.State().clientWidth == winW && win.State().clientHeight == winH; });
	int w = 0, h = 0;
	const bool haveGeometry = Geometry(&w, &h);
	Check(haveGeometry && w == winW && h == winH, "the server is back at the windowed size %dx%d (got %dx%d)", winW, winH, w, h);

	// No-op when already there.
	const int before = g_events.resizeCount;
	win.SetFullscreen(false);
	PumpFor(300);
	Check(g_events.resizeCount == before, "SetFullscreen(false) when windowed does nothing");
}

void SendDeleteWindow()
{
	XEvent ev{};
	ev.xclient.type = ClientMessage;
	ev.xclient.window = g_win;
	ev.xclient.message_type = XInternAtom(g_chk, "WM_PROTOCOLS", False);
	ev.xclient.format = 32;
	ev.xclient.data.l[0] = static_cast<long>(XInternAtom(g_chk, "WM_DELETE_WINDOW", False));
	ev.xclient.data.l[1] = CurrentTime;
	XSendEvent(g_chk, g_win, False, NoEventMask, &ev);
	XSync(g_chk, False);
}

void ScenarioClose()
{
	OpenWindow(BaseConfig());
	ISystemWindow& win = GetSystemWindow();

	g_events.closeAnswer = false;
	SendDeleteWindow();
	WaitFor("OnCloseRequested (first request)", [] { return g_events.closeCalls >= 1; });
	Check(win.PumpEvents(), "PumpEvents stays true after a refused close");
	PumpFor(200);
	Check(win.PumpEvents(), "PumpEvents is still true");
	Check(g_events.closeCalls == 1, "OnCloseRequested was called once (got %d)", g_events.closeCalls);

	g_events.closeAnswer = true;
	SendDeleteWindow();
	WaitFor("OnCloseRequested (second request)", [] { return g_events.closeCalls >= 2; });
	Check(!win.PumpEvents(), "PumpEvents is false after an allowed close");
	Check(win.ExitCode() == 0, "an allowed close quits with code 0 (got %d), as on Win32", win.ExitCode());

	// RequestQuit carries its own code.
	win.RequestQuit(42);
	Check(win.ExitCode() == 42, "ExitCode() is 42 after RequestQuit(42)");
	Check(!win.PumpEvents(), "PumpEvents is false after RequestQuit");
}

// A GLX framebuffer config exists on the server for a 3.3 core window.
bool ProbeGlx(const char** why)
{
	Display* d = XOpenDisplay(nullptr);
	if (!d) { *why = "no display"; return false; }
	int err = 0, ev = 0;
	bool ok = false;
	if (!glXQueryExtension(d, &err, &ev)) {
		*why = "the X server has no GLX extension";
	} else {
		const int attribs[] = { GLX_X_RENDERABLE, True, GLX_DRAWABLE_TYPE, GLX_WINDOW_BIT, GLX_RENDER_TYPE, GLX_RGBA_BIT,
		                        GLX_DOUBLEBUFFER, True, None };
		int n = 0;
		GLXFBConfig* fbc = glXChooseFBConfig(d, DefaultScreen(d), attribs, &n);
		if (!fbc || n == 0) *why = "GLX offers no double-buffered RGBA framebuffer config";
		else ok = true;
		if (fbc) XFree(fbc);
	}
	XCloseDisplay(d);
	return ok;
}

void ScenarioGl()
{
	const char* why = "";
	if (!ProbeGlx(&why))
		Skip("%s", why);

	LinuxGlRequest req;
	req.major = 3; req.minor = 3; req.coreProfile = true;
	LinuxWindow_RequestGl(req);
	OpenWindow(BaseConfig());
	ISystemWindow& win = GetSystemWindow();

	Check(LinuxGl_CreateContext(), "LinuxGl_CreateContext() succeeded");
	Check(LinuxGl_MakeCurrent(), "LinuxGl_MakeCurrent() succeeded");

	using PFNGetString = const unsigned char* (*)(unsigned);
	using PFNGetIntegerv = void (*)(unsigned, int*);
	PFNGetString glGetStringFn = reinterpret_cast<PFNGetString>(LinuxGl_GetProcAddress("glGetString"));
	Check(glGetStringFn != nullptr, "LinuxGl_GetProcAddress(\"glGetString\") is non-null");
	if (glGetStringFn) {
		const unsigned char* version = glGetStringFn(0x1F02 /* GL_VERSION */);
		Check(version != nullptr, "glGetString(GL_VERSION) is non-null (%s)", version ? reinterpret_cast<const char*>(version) : "null");
		PFNGetIntegerv glGetIntegervFn = reinterpret_cast<PFNGetIntegerv>(LinuxGl_GetProcAddress("glGetIntegerv"));
		if (glGetIntegervFn) {
			int major = 0, minor = 0;
			glGetIntegervFn(0x821B /* GL_MAJOR_VERSION */, &major);
			glGetIntegervFn(0x821C /* GL_MINOR_VERSION */, &minor);
			Check(major > 3 || (major == 3 && minor >= 3), "the context is 3.3 or newer (%d.%d)", major, minor);
		}
	}

	LinuxGl_SetSwapInterval(0);
	IPresentSurface* surface = win.Presentation();
	Check(surface != nullptr, "Presentation() is available");
	if (surface) {
		int dw = 0, dh = 0;
		surface->GetDrawableSize(&dw, &dh);
		Check(dw == kReqW && dh == kReqH, "GetDrawableSize is %dx%d", dw, dh);
		for (int i = 0; i < 3; ++i) {
			surface->SwapBuffers();
			PumpFor(30);
		}
		Check(true, "three SwapBuffers calls returned");
	}
	Check(CountLogLines("GLX: chose visual") == 1, "the log names the chosen GLX visual");
	LinuxGl_DestroyContext();
	Check(true, "LinuxGl_DestroyContext() returned");
}

// --- Vulkan, with the few types it needs declared here -----------------------
struct VkInstanceCreateInfoLocal {
	int sType;                       // VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO = 1
	const void* pNext;
	unsigned flags;
	const void* pApplicationInfo;
	unsigned enabledLayerCount;
	const char* const* ppEnabledLayerNames;
	unsigned enabledExtensionCount;
	const char* const* ppEnabledExtensionNames;
};
struct VkExtensionPropertiesLocal {
	char extensionName[256];
	unsigned specVersion;
};

void ScenarioVulkan()
{
	void* loader = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
	if (!loader)
		Skip("no Vulkan loader (libvulkan.so.1 not found)");

	using PFNVoid = void (*)();
	using PFNGipa = PFNVoid (*)(void*, const char*);
	using PFNEnumExt = int (*)(const char*, unsigned*, VkExtensionPropertiesLocal*);
	using PFNCreateInstance = int (*)(const VkInstanceCreateInfoLocal*, const void*, void**);
	using PFNDestroyInstance = void (*)(void*, const void*);
	using PFNDestroySurface = void (*)(void*, unsigned long long, const void*);

	PFNGipa gipa = reinterpret_cast<PFNGipa>(dlsym(loader, "vkGetInstanceProcAddr"));
	if (!gipa)
		Skip("libvulkan.so.1 has no vkGetInstanceProcAddr");
	PFNEnumExt enumExt = reinterpret_cast<PFNEnumExt>(gipa(nullptr, "vkEnumerateInstanceExtensionProperties"));
	PFNCreateInstance createInstance = reinterpret_cast<PFNCreateInstance>(gipa(nullptr, "vkCreateInstance"));
	if (!enumExt || !createInstance)
		Skip("the Vulkan loader would not give vkCreateInstance");

	OpenWindow(BaseConfig());
	ISystemWindow& win = GetSystemWindow();
	IPresentSurface* surface = win.Presentation();
	Check(surface != nullptr, "Presentation() is available");
	if (!surface)
		Exit(1);

	uint32_t count = 0;
	const char* const* exts = surface->RequiredVkInstanceExtensions(&count);
	Check(exts && count == 2 && std::strcmp(exts[0], "VK_KHR_surface") == 0 && std::strcmp(exts[1], "VK_KHR_xlib_surface") == 0,
	      "RequiredVkInstanceExtensions is VK_KHR_surface, VK_KHR_xlib_surface (count %u)", count);

	unsigned have = 0;
	enumExt(nullptr, &have, nullptr);
	std::vector<VkExtensionPropertiesLocal> props(have);
	if (have) enumExt(nullptr, &have, props.data());
	for (uint32_t i = 0; i < count; ++i) {
		bool found = false;
		for (unsigned j = 0; j < have; ++j)
			if (std::strcmp(props[j].extensionName, exts[i]) == 0) found = true;
		if (!found)
			Skip("the Vulkan instance does not offer %s (no ICD with X11 presentation)", exts[i]);
	}

	VkInstanceCreateInfoLocal ici{};
	ici.sType = 1;
	ici.enabledExtensionCount = count;
	ici.ppEnabledExtensionNames = exts;
	void* instance = nullptr;
	const int r = createInstance(&ici, nullptr, &instance);
	if (r != 0 || !instance)
		Skip("vkCreateInstance failed (VkResult %d): no usable Vulkan ICD", r);

	unsigned long long vkSurface = 0;
	const bool ok = surface->CreateVkSurface(instance, &vkSurface);
	Check(ok, "CreateVkSurface() returned true");
	Check(vkSurface != 0, "the surface handle is non-null");

	PFNDestroySurface destroySurface = reinterpret_cast<PFNDestroySurface>(gipa(instance, "vkDestroySurfaceKHR"));
	if (ok && destroySurface) destroySurface(instance, vkSurface, nullptr);
	PFNDestroyInstance destroyInstance = reinterpret_cast<PFNDestroyInstance>(gipa(instance, "vkDestroyInstance"));
	if (destroyInstance) destroyInstance(instance, nullptr);
}

void ScenarioSoftLibs()
{
	// The ctest entry sets this; set it here too so a hand run behaves the same.
	setenv("SHARED_WINDOW_NO_DLOPEN", "xfixes,xi,xcursor,xtst,xrandr,xss", 0);
	Say("INFO", "SHARED_WINDOW_NO_DLOPEN=%s", getenv("SHARED_WINDOW_NO_DLOPEN"));

	ScenarioCreate();   // the window must come up and pass every create check without the libraries

	const char* groups[] = { "XFixes", "XTEST", "XRandR", "XInput2", "Xcursor", "XScreenSaver" };
	for (const char* g : groups) {
		const int n = CountLogLines("X11Libs: ", g);
		bool one = false;
		for (const std::string& line : g_log)
			if (line.find("X11Libs: ") != std::string::npos && line.find(g) != std::string::npos &&
			    line.find("not available") != std::string::npos)
				one = true;
		Check(n == 1 && one, "%s logged as \"not available\"", g);
	}
	Check(CountLogLines("X11Libs: ", "not available") == 6, "six \"not available\" lines in all (got %d)", CountLogLines("X11Libs: ", "not available"));

	// Without XRandR the monitor list is the whole screen as one primary monitor.
	const std::vector<LinuxMonitor> mons = X11_ListMonitors(g_chk, X11Libs_Get(g_chk));
	Check(mons.size() == 1, "without XRandR the monitor list has one entry (got %zu)", mons.size());
	if (!mons.empty()) {
		const int sw = DisplayWidth(g_chk, DefaultScreen(g_chk)), sh = DisplayHeight(g_chk, DefaultScreen(g_chk));
		Check(mons[0].primary && mons[0].id.empty() && mons[0].refreshHz == 0.0, "the fallback monitor is primary, has no id and refresh 0");
		Check(mons[0].rect.left == 0 && mons[0].rect.top == 0 && mons[0].rect.width() == sw && mons[0].rect.height() == sh,
		      "the fallback monitor is the whole screen %dx%d", sw, sh);
	}
	Check(Display_QueryRefreshHz(GetSystemWindow().NativeHandle()) == 0.0, "Display_QueryRefreshHz is 0 when the refresh is unknown");
}

// ===========================================================================
// Monitors, placement, hints, refresh rate (Task 4.1)
// ===========================================================================
// Closes the window and the second connection so the next OpenWindow starts clean.
void CloseWindow()
{
	GetSystemWindow().Destroy();
	if (g_chk) {
		XCloseDisplay(g_chk);
		g_chk = nullptr;
	}
	g_win = 0;
}

std::vector<LinuxMonitor> Monitors() { return X11_ListMonitors(g_chk, X11Libs_Get(g_chk)); }

// The client's top-left on the root, from the server.
bool ClientAbs(int* x, int* y)
{
	Window child = 0;
	XSync(g_chk, False);
	return XTranslateCoordinates(g_chk, g_win, DefaultRootWindow(g_chk), 0, 0, x, y, &child) != 0;
}

bool CardinalProp(const char* name, unsigned long* value)
{
	const Atom prop = XInternAtom(g_chk, name, False);
	Atom type = None;
	int format = 0;
	unsigned long n = 0, after = 0;
	unsigned char* data = nullptr;
	bool ok = false;
	XSync(g_chk, False);
	if (XGetWindowProperty(g_chk, g_win, prop, 0, 1, False, XA_CARDINAL, &type, &format, &n, &after, &data) == Success && data) {
		if (type == XA_CARDINAL && format == 32 && n == 1) {
			*value = static_cast<unsigned long>(*reinterpret_cast<long*>(data));
			ok = true;
		}
		XFree(data);
	}
	return ok;
}

bool NormalHints(XSizeHints* out)
{
	long supplied = 0;
	*out = XSizeHints{};
	XSync(g_chk, False);
	return XGetWMNormalHints(g_chk, g_win, out, &supplied) != 0;
}

void PrintMonitors(const std::vector<LinuxMonitor>& mons)
{
	for (size_t i = 0; i < mons.size(); ++i) {
		const LinuxMonitor& m = mons[i];
		Say("INFO", "monitor %zu: id=\"%s\" %s rect=%d,%d %dx%d work=%d,%d %dx%d refresh=%.3f Hz", i + 1, m.id.c_str(),
		    m.primary ? "primary" : "secondary", m.rect.left, m.rect.top, m.rect.width(), m.rect.height(),
		    m.work.left, m.work.top, m.work.width(), m.work.height(), m.refreshHz);
	}
}

bool Inside(int x, int y, int w, int h, const SysRect& r)
{
	return x >= r.left && y >= r.top && x + w <= r.right && y + h <= r.bottom;
}

void ScenarioMonitorList()
{
	OpenWindow(BaseConfig());
	const std::vector<LinuxMonitor> mons = Monitors();
	PrintMonitors(mons);
	Check(!mons.empty(), "the monitor list is not empty (%zu)", mons.size());
	int primaries = 0;
	bool sane = true, sorted = true;
	for (size_t i = 0; i < mons.size(); ++i) {
		if (mons[i].primary) ++primaries;
		if (mons[i].rect.width() <= 0 || mons[i].rect.height() <= 0) sane = false;
		if (i > 0 && mons[i].primary) sorted = false;
		if (i > 1 && mons[i].rect.left < mons[i - 1].rect.left) sorted = false;
	}
	Check(primaries == 1, "exactly one primary monitor (got %d)", primaries);
	Check(sane, "every monitor has a positive size");
	Check(sorted, "the list is primary first, then left to right");
	Check(!mons.empty() && mons[0].primary, "the first entry is the primary");
	bool workInside = true;
	for (const LinuxMonitor& m : mons)
		if (m.work.left < m.rect.left || m.work.top < m.rect.top || m.work.right > m.rect.right || m.work.bottom > m.rect.bottom ||
		    m.work.width() <= 0 || m.work.height() <= 0)
			workInside = false;
	Check(workInside, "every work rect lies inside its monitor rect");
}

void ScenarioHints()
{
	// 1. Resizable: the minimum from the config, no maximum, no aspect.
	{
		WindowConfig c = BaseConfig();
		c.minClientWidth = 400;
		c.minClientHeight = 300;
		OpenWindow(c);
		XSizeHints h;
		Check(NormalHints(&h), "WM_NORMAL_HINTS is set");
		Check((h.flags & PMinSize) && h.min_width == 400 && h.min_height == 300,
		      "PMinSize equals the config minimum (flags 0x%lx, min %dx%d)", h.flags, h.min_width, h.min_height);
		Check(!(h.flags & PMaxSize), "a resizable window has no PMaxSize");
		Check(!(h.flags & PAspect), "no PAspect when lockAspect is false");
		CloseWindow();
	}
	// 2. Not resizable: min == max == the client size.
	{
		WindowConfig c = BaseConfig();
		c.resizable = false;
		OpenWindow(c);
		XSizeHints h;
		Check(NormalHints(&h), "WM_NORMAL_HINTS is set (fixed)");
		Check((h.flags & PMinSize) && (h.flags & PMaxSize), "PMinSize and PMaxSize are both set (flags 0x%lx)", h.flags);
		Check(h.min_width == h.max_width && h.min_height == h.max_height, "min equals max (%dx%d / %dx%d)",
		      h.min_width, h.min_height, h.max_width, h.max_height);
		Check(h.min_width == kReqW && h.min_height == kReqH, "and both are the client size %dx%d", kReqW, kReqH);
		CloseWindow();
	}
	// 3. Locked aspect, 1280x720 -> 16:9.
	{
		WindowConfig c = BaseConfig();
		c.clientWidth = 1280;
		c.clientHeight = 720;
		c.lockAspect = true;
		OpenWindow(c);
		XSizeHints h;
		Check(NormalHints(&h), "WM_NORMAL_HINTS is set (aspect)");
		Check((h.flags & PAspect) != 0, "PAspect is set (flags 0x%lx)", h.flags);
		Check(h.min_aspect.x * 9 == h.min_aspect.y * 16, "min_aspect is 16:9 (%d:%d)", h.min_aspect.x, h.min_aspect.y);
		Check(h.min_aspect.x == h.max_aspect.x && h.min_aspect.y == h.max_aspect.y, "min_aspect equals max_aspect");
		CloseWindow();
	}
	// 4. An explicit aspectRatio wins over the client size.
	{
		WindowConfig c = BaseConfig();
		c.lockAspect = true;
		c.aspectRatio = 4.0f / 3.0f;
		OpenWindow(c);
		XSizeHints h;
		const bool ok = NormalHints(&h);
		Check(ok && (h.flags & PAspect) && h.min_aspect.x * 3 == h.min_aspect.y * 4,
		      "an explicit aspectRatio of 4/3 gives 4:3 (%d:%d)", h.min_aspect.x, h.min_aspect.y);
	}
}

void ScenarioPlacement()
{
	WindowConfig c = BaseConfig();
	c.startingMonitor = 1;
	OpenWindow(c);
	const std::vector<LinuxMonitor> mons = Monitors();
	PrintMonitors(mons);
	const LinuxMonitor& m = mons[static_cast<size_t>(PickMonitor(mons, 1, ""))];
	int x = 0, y = 0;
	Check(ClientAbs(&x, &y), "the server answers the client position");
	int w = 0, h = 0;
	Geometry(&w, &h);
	Say("INFO", "client %dx%d at %d,%d; monitor 1 work rect %d,%d,%d,%d", w, h, x, y, m.work.left, m.work.top, m.work.right, m.work.bottom);
	Check(Inside(x, y, w, h, m.work), "the client rect lies inside monitor 1's work rect");

	// The frame-extents correction moves the window at most once, and when it did
	// the FRAME (client plus the extents the window manager reports) is centered.
	const int moves = CountLogLines("frame extents", "moving the frame");
	Check(moves <= 1, "the frame-extents correction moved the window at most once (%d)", moves);
	if (moves == 1) {
		const Atom ext = XInternAtom(g_chk, "_NET_FRAME_EXTENTS", False);
		Atom type = None;
		int format = 0;
		unsigned long n = 0, after = 0;
		unsigned char* data = nullptr;
		if (XGetWindowProperty(g_chk, g_win, ext, 0, 4, False, XA_CARDINAL, &type, &format, &n, &after, &data) == Success && data && n >= 4) {
			const long* e = reinterpret_cast<const long*>(data);
			const int fx = x - static_cast<int>(e[0]), fy = y - static_cast<int>(e[2]);
			const int fw = w + static_cast<int>(e[0] + e[1]), fh = h + static_cast<int>(e[2] + e[3]);
			const int dx = (fx + fw / 2) - (m.work.left + m.work.width() / 2);
			const int dy = (fy + fh / 2) - (m.work.top + m.work.height() / 2);
			Check(std::abs(dx) <= 1 && std::abs(dy) <= 1, "the frame %dx%d is centered in the work area (off by %d,%d)", fw, fh, dx, dy);
		} else {
			Check(false, "the window moved but the server has no _NET_FRAME_EXTENTS");
		}
		if (data) XFree(data);
	} else {
		Say("INFO", "the correction did not move the window here (no extents, or the window manager placed it elsewhere)");
	}
}

void ScenarioPlacementMonitor2()
{
	// The host asks for monitor 2; it needs a second monitor to mean anything.
	Window_SetLogCallback(LogCallback);
	Display* probe = XOpenDisplay(nullptr);
	const std::vector<LinuxMonitor> mons = X11_ListMonitors(probe, X11Libs_Get(probe));
	XCloseDisplay(probe);
	if (mons.size() < 2)
		Skip("the X server has %zu monitor(s); monitor 2 does not exist", mons.size());
	WindowConfig c = BaseConfig();
	c.startingMonitor = 2;
	OpenWindow(c);
	const LinuxMonitor& m = mons[1];
	int x = 0, y = 0, w = 0, h = 0;
	ClientAbs(&x, &y);
	Geometry(&w, &h);
	Say("INFO", "client %dx%d at %d,%d; monitor 2 work rect %d,%d,%d,%d", w, h, x, y, m.work.left, m.work.top, m.work.right, m.work.bottom);
	Check(Inside(x, y, w, h, m.work), "the client rect lies inside monitor 2's work rect");
}

void ScenarioFullscreenMonitor2()
{
	Window_SetLogCallback(LogCallback);
	Display* probe = XOpenDisplay(nullptr);
	const std::vector<LinuxMonitor> mons = X11_ListMonitors(probe, X11Libs_Get(probe));
	XCloseDisplay(probe);
	if (mons.size() < 2)
		Skip("the X server has %zu monitor(s); monitor 2 does not exist", mons.size());
	WindowConfig c = BaseConfig();
	c.startingMonitor = 2;
	OpenWindow(c);
	if (!AtomListHas(DefaultRootWindow(g_chk), "_NET_SUPPORTED", "_NET_WM_STATE_FULLSCREEN"))
		Skip("the window manager does not list _NET_WM_STATE_FULLSCREEN in _NET_SUPPORTED");
	const LinuxMonitor& m = mons[1];
	GetSystemWindow().SetFullscreen(true);
	WaitFor("_NET_WM_STATE to contain FULLSCREEN on the server", [] { return ServerFullscreen(); });
	PumpFor(500);
	int x = 0, y = 0, w = 0, h = 0;
	ClientAbs(&x, &y);
	Geometry(&w, &h);
	Say("INFO", "fullscreen client %dx%d at %d,%d; monitor 2 rect %d,%d %dx%d", w, h, x, y, m.rect.left, m.rect.top, m.rect.width(), m.rect.height());
	Check(Inside(x, y, w, h, m.rect), "the fullscreen window lies inside monitor 2's rect");
}

void ScenarioBypassCompositor()
{
	OpenWindow(BaseConfig());
	ISystemWindow& win = GetSystemWindow();
	auto bypassIs = [](unsigned long want, const char* when) {
		unsigned long v = 99;
		const bool got = CardinalProp("_NET_WM_BYPASS_COMPOSITOR", &v);
		Check(got && v == want, "%s: _NET_WM_BYPASS_COMPOSITOR is %lu (got %s %lu)", when, want, got ? "value" : "no property", v);
	};
	bypassIs(0, "windowed");
	win.SetFullscreen(true);
	bypassIs(1, "fullscreen");
	win.SetFullscreen(false);
	bypassIs(0, "windowed again");
	CloseWindow();

	WindowConfig c = BaseConfig();
	c.fullscreen = true;
	OpenWindow(c);
	bypassIs(1, "a fullscreen start");
}

// A window that cannot be resized still goes fullscreen, and gets its fixed size
// back after.
void ScenarioFullscreenFixed()
{
	WindowConfig c = BaseConfig();
	c.resizable = false;
	OpenWindow(c);
	if (!AtomListHas(DefaultRootWindow(g_chk), "_NET_SUPPORTED", "_NET_WM_STATE_FULLSCREEN"))
		Skip("the window manager does not list _NET_WM_STATE_FULLSCREEN in _NET_SUPPORTED");
	ISystemWindow& win = GetSystemWindow();
	win.SetFullscreen(true);
	WaitFor("_NET_WM_STATE to contain FULLSCREEN on the server", [] { return ServerFullscreen(); });
	WaitFor("the window to grow beyond its fixed size", [&] {
		return win.State().clientWidth > kReqW || win.State().clientHeight > kReqH; });
	XSizeHints h;
	const bool haveHints = NormalHints(&h);
	Check(haveHints && !(h.flags & PMaxSize), "while fullscreen the maximum size hint is lifted (flags 0x%lx)", h.flags);
	win.SetFullscreen(false);
	WaitFor("_NET_WM_STATE to drop FULLSCREEN on the server", [] { return !ServerFullscreen(); });
	WaitFor("the fixed size to come back", [&] {
		return win.State().clientWidth == kReqW && win.State().clientHeight == kReqH; });
	Check(NormalHints(&h) && (h.flags & PMaxSize) && h.max_width == kReqW && h.max_height == kReqH &&
	      h.min_width == kReqW && h.min_height == kReqH, "after fullscreen min == max == %dx%d again", kReqW, kReqH);
}

void ScenarioRefresh()
{
	OpenWindow(BaseConfig());
	const std::vector<LinuxMonitor> mons = Monitors();
	PrintMonitors(mons);
	int x = 0, y = 0, w = 0, h = 0;
	ClientAbs(&x, &y);
	Geometry(&w, &h);
	const int cx = x + w / 2, cy = y + h / 2;
	double expected = 0.0;
	for (const LinuxMonitor& m : mons)
		if (cx >= m.rect.left && cx < m.rect.right && cy >= m.rect.top && cy < m.rect.bottom)
			expected = m.refreshHz;
	const double hz = Display_QueryRefreshHz(GetSystemWindow().NativeHandle());
	Say("INFO", "Display_QueryRefreshHz = %.3f (window center %d,%d)", hz, cx, cy);
	Check(hz == 0.0 || (hz > 20.0 && hz < 600.0), "the refresh is 0 (unknown) or plausible (%.3f)", hz);
	Check(std::fabs(hz - expected) < 1e-6, "it equals the refresh of the monitor holding the window's center (%.3f vs %.3f)", hz, expected);
	Check(Display_QueryRefreshHz(nullptr) == hz, "the argument is ignored");
}

void ScenarioIcon()
{
	OpenWindow(BaseConfig());
	const uint32_t px[6] = { 0xFF112233u, 0x80FF0000u, 0x00000000u, 0xFFFFFFFFu, 0xFF00FF00u, 0xFF0000FFu };
	LinuxWindow_SetIcon(px, 3, 2);
	const Atom prop = XInternAtom(g_chk, "_NET_WM_ICON", False);
	Atom type = None;
	int format = 0;
	unsigned long n = 0, after = 0;
	unsigned char* data = nullptr;
	XSync(g_chk, False);
	bool got = XGetWindowProperty(g_chk, g_win, prop, 0, 64, False, XA_CARDINAL, &type, &format, &n, &after, &data) == Success && data;
	Check(got && type == XA_CARDINAL && format == 32 && n == 8, "_NET_WM_ICON holds 2 + 6 cardinals (got %lu)", got ? n : 0ul);
	if (got && n == 8) {
		const long* p = reinterpret_cast<const long*>(data);
		Check(p[0] == 3 && p[1] == 2, "the width and height come first (%ld x %ld)", p[0], p[1]);
		bool same = true;
		for (int i = 0; i < 6; ++i)
			if ((static_cast<uint32_t>(p[2 + i]) & 0xFFFFFFFFu) != px[i]) same = false;
		Check(same, "the ARGB pixels follow unchanged");
	}
	if (data) XFree(data);

	LinuxWindow_SetIcon(nullptr, 0, 0);
	data = nullptr;
	XSync(g_chk, False);
	got = XGetWindowProperty(g_chk, g_win, prop, 0, 64, False, XA_CARDINAL, &type, &format, &n, &after, &data) == Success;
	Check(got && type == None, "SetIcon(nullptr) removes the property");
	if (data) XFree(data);
}

// ===========================================================================
// Cursor scenarios (Task 3.3)
//
// What the server shows is read through XFixesGetCursorImage on the second
// connection: the cursor under the pointer, so the pointer has to be over the
// window under test. Under XWayland a client cannot always put it there; when
// it cannot be put there the scenario says SKIP with the reason, it does not
// pass.
// ===========================================================================
struct SeenCursor {
	bool ok = false;
	int  w = 0, h = 0, xhot = 0, yhot = 0;
	bool transparent = false;
	unsigned long hotPixel = 0;
	unsigned long long hash = 0;   // of size, hotspot and pixels
};

SeenCursor ReadCursor()
{
	SeenCursor s;
	XSync(g_chk, False);
	XFixesCursorImage* im = XFixesGetCursorImage(g_chk);
	if (!im)
		return s;
	s.ok = true;
	s.w = im->width;
	s.h = im->height;
	s.xhot = im->xhot;
	s.yhot = im->yhot;
	s.transparent = true;
	for (int i = 0; i < im->width * im->height; ++i)
		if ((im->pixels[i] >> 24) != 0)
			s.transparent = false;
	if (im->xhot < im->width && im->yhot < im->height)
		s.hotPixel = im->pixels[im->yhot * im->width + im->xhot] & 0xFFFFFFFFul;   // a CARD32 in an unsigned long, sign-extended by Xlib
	const auto mix = [&s](unsigned long long v) { s.hash = (s.hash ^ v) * 1099511628211ull; };
	s.hash = 1469598103934665603ull;
	mix(im->width); mix(im->height); mix(im->xhot); mix(im->yhot);
	for (int i = 0; i < im->width * im->height; ++i)
		mix(im->pixels[i] & 0xFFFFFFFFul);
	XFree(im);
	return s;
}

void RequireXFixes()
{
	int ev = 0, er = 0;
	if (!XFixesQueryExtension(g_chk, &ev, &er))
		Skip("the X server has no XFIXES extension: the cursor image cannot be read");
}

// True when the server's pointer is inside the window under test.
bool PointerInWindow()
{
	XSync(g_chk, False);
	Window root = DefaultRootWindow(g_chk), rr = 0, child = 0;
	int px = 0, py = 0, wx = 0, wy = 0;
	unsigned mask = 0;
	if (!XQueryPointer(g_chk, root, &rr, &child, &px, &py, &wx, &wy, &mask))
		return false;
	int ox = 0, oy = 0;
	Window c = 0;
	XTranslateCoordinates(g_chk, g_win, root, 0, 0, &ox, &oy, &c);
	int w = 0, h = 0;
	if (!Geometry(&w, &h))
		return false;
	return px >= ox && py >= oy && px < ox + w && py < oy + h;
}

// Puts the pointer in the middle of the window: a warp first, then XTEST motion
// (the road real input travels). False when the server did not move it there.
bool BringPointerInto()
{
	if (PointerInWindow())
		return true;
	int w = 0, h = 0;
	Geometry(&w, &h);
	int ox = 0, oy = 0;
	Window c = 0;
	XTranslateCoordinates(g_chk, g_win, DefaultRootWindow(g_chk), 0, 0, &ox, &oy, &c);
	XWarpPointer(g_chk, None, g_win, 0, 0, 0, 0, w / 2, h / 2);
	XSync(g_chk, False);
	PumpFor(100);
	if (PointerInWindow())
		return true;
	XTestFakeMotionEvent(g_chk, -1, ox + w / 2, oy + h / 2, 0);
	XSync(g_chk, False);
	PumpFor(150);
	return PointerInWindow();
}

// Asks the server for a pointer grab from the second connection. The answer
// code is the server's: GrabSuccess (0) means nobody else holds one, and the
// grab is let go at once; AlreadyGrabbed (1) means our window does.
int ProbeGrab()
{
	XSync(g_chk, False);
	const int r = XGrabPointer(g_chk, DefaultRootWindow(g_chk), False, ButtonPressMask,
	                           GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
	if (r == GrabSuccess)
		XUngrabPointer(g_chk, CurrentTime);
	XSync(g_chk, False);
	return r;
}

const char* GrabName(int r)
{
	switch (r) {
	case 0: return "GrabSuccess";
	case 1: return "AlreadyGrabbed";
	case 2: return "GrabInvalidTime";
	case 3: return "GrabNotViewable";
	case 4: return "GrabFrozen";
	default: return "?";
	}
}

// The pump-and-sleep loop in whole frames, as a game would run it.
void PumpFrames(int n)
{
	g_waiting = "pumping frames";
	for (int i = 0; i < n; ++i) {
		GetSystemWindow().PumpEvents();
		Sleep10ms();
	}
	g_waiting = "(between waits)";
}

// ---------------------------------------------------------------------------
// Focus. WSLg windows are real desktop windows: another window can take the
// keyboard focus in the middle of a run. By the spec a hidden cursor is SHOWN and
// the grab is dropped while the window is unfocused, so a check that needs the
// hidden cursor or the grab cannot be judged then. Such a check goes through
// FocusedStep: the step (action plus the read) runs, and if the window is
// unfocused afterwards the host gives it the focus from the second connection and
// runs the step again. At most 3 recoveries per scenario; if focus cannot be had,
// the scenario SKIPs. A check is never judged on a read taken while unfocused.
// ---------------------------------------------------------------------------
int g_focusRecoveries = 0;

[[noreturn]] void SkipNoFocus()
{
	Skip("the window lost keyboard focus during the run (another window on the desktop took it); the check needs focus");
}

bool RegainFocus()
{
	XSetInputFocus(g_chk, g_win, RevertToParent, CurrentTime);
	XSync(g_chk, False);
	g_waiting = "the window to regain the keyboard focus";
	const auto end = Clock::now() + std::chrono::milliseconds(1000);
	while (!GetSystemWindow().State().focused && Clock::now() < end) {
		GetSystemWindow().PumpEvents();
		Sleep10ms();
	}
	g_waiting = "(between waits)";
	return GetSystemWindow().State().focused;
}

void RecoverFocus()
{
	if (++g_focusRecoveries > 3 || !RegainFocus())
		SkipNoFocus();
	Say("INFO", "focus was lost to another window; given back (recovery %d of 3), repeating the step", g_focusRecoveries);
}

template <class Step>
void FocusedStep(Step step, bool ensureFirst = true)
{
	if (ensureFirst && !GetSystemWindow().State().focused)
		RecoverFocus();
	for (;;) {
		step();
		if (GetSystemWindow().State().focused)
			return;
		RecoverFocus();
	}
}

void ScenarioHiddenAtStart()
{
	WindowConfig cfg = BaseConfig();
	cfg.cursorVisible = false;
	OpenWindow(cfg);
	RequireXFixes();
	PumpFrames(15);

	// With no motion injected, the module's own creation cursor and priming have
	// to have it right, and the pointer has to be over the window for the server
	// to show any cursor of ours. Under XWayland a client cannot warp the pointer
	// into its window (the module's warp and one-pixel nudge need a pointer that is
	// already inside), and a pointer nobody moved rests at 0,0, outside the
	// centered window. The host then places the pointer itself (XTEST motion, a
	// position, not a cursor change) and says so: the check that follows still reads
	// a cursor the module made, but the module's own priming was not enough to get
	// the pointer there.
	if (!PointerInWindow()) {
		Say("INFO", "the pointer is not over the window after the priming frames (no warp can put it there under "
		            "this server); the host places it with XTEST motion");
		if (!BringPointerInto())
			Skip("the pointer could not be put over the window (warp and XTEST motion both left it outside), "
			     "so the cursor under it is not ours to read");
	}
	SeenCursor c;
	FocusedStep([&] { PumpFrames(1); c = ReadCursor(); });
	Check(c.ok, "XFixesGetCursorImage answered");
	Check(c.transparent, "the cursor over a window created hidden is fully transparent (%dx%d)", c.w, c.h);
	Check(!GetSystemWindow().State().cursorClipped, "hiding alone takes no grab (State().cursorClipped false)");
	Check(ProbeGrab() == GrabSuccess, "hiding alone holds no pointer grab");
}

void ScenarioHideShow()
{
	OpenWindow(BaseConfig());
	ISystemWindow& win = GetSystemWindow();
	RequireXFixes();
	if (!BringPointerInto())
		Skip("the pointer could not be put over the window (warp and XTEST motion both left it outside)");
	PumpFrames(15);

	SeenCursor c = ReadCursor();
	Check(c.ok && !c.transparent, "a visible cursor is not transparent at the start");

	FocusedStep([&] { win.SetCursorVisible(false); PumpFrames(3); c = ReadCursor(); });
	Check(c.ok && c.transparent, "after SetCursorVisible(false) the cursor is transparent");

	win.SetCursorVisible(true);
	PumpFrames(3);
	c = ReadCursor();
	Check(c.ok && !c.transparent, "after SetCursorVisible(true) the cursor is not transparent");

	// Hide and show are reference counted by the server. Ten cycles then a show
	// must leave the cursor visible: the module acts on transitions only.
	for (int i = 0; i < 10; ++i) {
		win.SetCursorVisible(false);
		win.SetCursorVisible(false);   // repeated: not a second hide
		PumpFrames(1);
		win.SetCursorVisible(true);
		PumpFrames(1);
	}
	win.SetCursorVisible(true);
	PumpFrames(3);
	c = ReadCursor();
	Check(c.ok && !c.transparent, "ten hide/show cycles then show: the cursor is still not transparent");
	Check(!win.State().cursorClipped, "hiding and showing took no grab");
}

void ScenarioConfine()
{
	OpenWindow(BaseConfig());
	ISystemWindow& win = GetSystemWindow();
	const bool pointerIn = BringPointerInto();
	int ev = 0, er = 0;
	const bool haveFixes = XFixesQueryExtension(g_chk, &ev, &er) != 0;

	Check(ProbeGrab() == GrabSuccess, "before enabling, the second connection can take a pointer grab");
	Check(!win.State().cursorClipped, "State().cursorClipped is false before enabling");

	int r = GrabSuccess;
	bool clipped = false;
	FocusedStep([&] {
		win.EnableCursorClip(true);
		r = GrabSuccess;
		for (int i = 0; i < 30; ++i) {
			PumpFrames(1);
			r = ProbeGrab();
			if (r == AlreadyGrabbed)
				break;
		}
		clipped = win.State().cursorClipped;
	});
	if (r != AlreadyGrabbed) {
		// The server answered our own grab with something other than success, or
		// took it and dropped it: report the server's answer code.
		std::string ours;
		for (const std::string& line : g_log)
			if (line.find("XGrabPointer failed") != std::string::npos)
				ours = line;
		if (!ours.empty())
			Skip("this server refuses the window's XGrabPointer: \"%s\"", ours.c_str());
		Fail("30 pumps after EnableCursorClip(true) the second connection's grab answered %s (%d), "
		     "not AlreadyGrabbed, and the module logged no grab failure", GrabName(r), r);
	}
	Check(r == AlreadyGrabbed, "the second connection's XGrabPointer answers AlreadyGrabbed (server code %d)", r);
	Check(clipped, "State().cursorClipped is true while the grab is held");

	if (pointerIn && haveFixes) {
		const SeenCursor c = ReadCursor();
		Check(c.ok && !c.transparent, "the cursor stayed visible while confined (hide is a separate state)");

		// Hide and show while the grab is held: the grab's own cursor follows.
		SeenCursor hidden;
		bool grabKept = false;
		FocusedStep([&] {
			win.SetCursorVisible(false);
			PumpFrames(3);
			hidden = ReadCursor();
			grabKept = win.State().cursorClipped && ProbeGrab() == AlreadyGrabbed;
		});
		Check(hidden.ok && hidden.transparent, "hiding while confined: the cursor is transparent");
		Check(grabKept, "hiding while confined keeps the grab");
		win.SetCursorVisible(true);
		PumpFrames(3);
		const SeenCursor shown = ReadCursor();
		Check(shown.ok && !shown.transparent, "showing while confined: the cursor is not transparent");
	} else {
		Say("INFO", "cursor visibility while confined not read (pointer in window = %d, XFixes = %d)", pointerIn, haveFixes);
	}

	win.EnableCursorClip(false);
	PumpFrames(2);
	Check(ProbeGrab() == GrabSuccess, "after EnableCursorClip(false) the second connection can grab again");
	Check(!win.State().cursorClipped, "State().cursorClipped is false after disabling");

	// The retry: another client holds a grab when confinement is asked for; the
	// module takes it every pump once the other client lets go.
	// The whole sequence is one focus-dependent step: repeated from the start (grab
	// released, confinement off) if the window lost focus in the middle of it.
	int held = -1;
	bool blockedWhileHeld = false, retried = false, ownsAfter = false;
	FocusedStep([&] {
		win.EnableCursorClip(false);
		PumpFrames(2);
		XUngrabPointer(g_chk, CurrentTime);
		held = XGrabPointer(g_chk, DefaultRootWindow(g_chk), False, ButtonPressMask,
		                    GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
		XSync(g_chk, False);
		if (held != GrabSuccess)
			return;
		win.EnableCursorClip(true);
		PumpFrames(5);
		blockedWhileHeld = !win.State().cursorClipped;
		XUngrabPointer(g_chk, CurrentTime);
		XSync(g_chk, False);
		const auto end = Clock::now() + std::chrono::milliseconds(3000);
		while (!win.State().cursorClipped && win.State().focused && Clock::now() < end)
			PumpFrames(1);
		retried = win.State().cursorClipped;
		ownsAfter = ProbeGrab() == AlreadyGrabbed;
	});
	Check(held == GrabSuccess, "the second connection takes a grab of its own (server code %d)", held);
	if (held == GrabSuccess) {
		Check(blockedWhileHeld, "while another client holds the grab, State().cursorClipped is false");
		Check(retried, "the pending grab was taken on retry");
		Check(CountLogLines("pointer grab acquired on retry") >= 1, "the log says the grab was acquired on retry");
		Check(ownsAfter, "after the retry the window holds the grab");
	}

	// Focus loss drops the grab: the window's own state, driven the way the
	// focus event drives it (a real FocusOut needs a window manager that moves focus).
	win.EnableCursorClip(false);
	PumpFrames(2);
	Check(ProbeGrab() == GrabSuccess, "no grab left behind at the end of the scenario");
}

void ScenarioClipNotAllowed()
{
	WindowConfig cfg = BaseConfig();
	cfg.cursorClipAllowed = false;
	OpenWindow(cfg);
	ISystemWindow& win = GetSystemWindow();

	win.EnableCursorClip(true);
	bool everGrabbed = false;
	for (int i = 0; i < 30; ++i) {
		PumpFrames(1);
		if (ProbeGrab() != GrabSuccess || win.State().cursorClipped)
			everGrabbed = true;
	}
	Check(!everGrabbed, "with cursorClipAllowed=false the window never grabs, however often it is enabled");
	win.ForceCursorClipUpdate();
	PumpFrames(2);
	Check(ProbeGrab() == GrabSuccess, "ForceCursorClipUpdate does not grab either");
}

void ScenarioClickDoesNotConfine()
{
	OpenWindow(BaseConfig());
	if (!BringPointerInto())
		Skip("the pointer could not be put over the window, so a click cannot reach it");
	PumpFrames(5);

	XTestFakeButtonEvent(g_chk, 1, True, 0);
	XTestFakeButtonEvent(g_chk, 1, False, 0);
	XSync(g_chk, False);
	WaitFor("the window to see the click", [] { return CountLogLines("click in the window") >= 1; }, 3000);
	PumpFrames(20);
	Check(ProbeGrab() == GrabSuccess, "a click in the window with clip off takes no pointer grab");
	Check(!GetSystemWindow().State().cursorClipped, "State().cursorClipped is still false after the click");
}

// Focus drives the cursor: losing it drops the grab and shows a hidden cursor,
// getting it back takes the grab and hides again; the focus events the window's
// own grab produces are not focus changes.
void ScenarioFocusLoss()
{
	WindowConfig cfg = BaseConfig();
	cfg.cursorVisible = false;
	OpenWindow(cfg);
	ISystemWindow& win = GetSystemWindow();
	int ev = 0, er = 0;
	const bool haveFixes = XFixesQueryExtension(g_chk, &ev, &er) != 0;
	const bool pointerIn = haveFixes && BringPointerInto();

	// Give the window the keyboard focus from the second connection.
	XSetInputFocus(g_chk, g_win, RevertToParent, CurrentTime);
	XSync(g_chk, False);
	{
		g_waiting = "the window to be focused";
		const auto end = Clock::now() + std::chrono::milliseconds(1500);
		while (!win.State().focused && Clock::now() < end)
			PumpFrames(1);
	}
	if (!win.State().focused)
		Skip("this server does not deliver FocusIn to the window after XSetInputFocus, so focus cannot be driven");

	int baseline = 0;
	bool clippedNow = false, grabHeld = false;
	SeenCursor fc;
	FocusedStep([&] {
		baseline = g_events.focusEvents;
		win.EnableCursorClip(true);
		const auto end = Clock::now() + std::chrono::milliseconds(3000);
		while (!win.State().cursorClipped && win.State().focused && Clock::now() < end)
			PumpFrames(1);
		PumpFrames(30);
		clippedNow = win.State().cursorClipped;
		grabHeld = ProbeGrab() == AlreadyGrabbed;
		fc = ReadCursor();
	});
	Check(clippedNow, "the grab is held");
	Check(g_events.focusEvents == baseline && win.State().focused,
	      "the window's own grab produced no focus change (%d events)", g_events.focusEvents - baseline);
	Check(grabHeld, "focused: the window holds the grab");
	if (pointerIn)
		Check(fc.ok && fc.transparent, "focused: the hidden cursor is transparent");

	// Focus lost.
	XSetInputFocus(g_chk, None, RevertToNone, CurrentTime);
	XSync(g_chk, False);
	WaitFor("State().focused to go false", [&] { return !win.State().focused; }, 2000);
	PumpFrames(5);
	Check(!win.State().cursorClipped, "unfocused: State().cursorClipped is false");
	Check(ProbeGrab() == GrabSuccess, "unfocused: the grab is dropped (the second connection can take one)");
	if (pointerIn) {
		const SeenCursor c = ReadCursor();
		Check(c.ok && !c.transparent, "unfocused: a hidden cursor is shown, so the desktop keeps its pointer");
	}

	// Focus back.
	bool backHeld = false;
	SeenCursor rc;
	FocusedStep([&] {
		XSetInputFocus(g_chk, g_win, RevertToParent, CurrentTime);
		XSync(g_chk, False);
		const auto end = Clock::now() + std::chrono::milliseconds(3000);
		while (!(win.State().focused && win.State().cursorClipped) && Clock::now() < end)
			PumpFrames(1);
		PumpFrames(5);
		backHeld = ProbeGrab() == AlreadyGrabbed;
		rc = ReadCursor();
	}, false);
	Check(backHeld, "refocused: the grab is back");
	if (pointerIn)
		Check(rc.ok && rc.transparent, "refocused: the cursor is hidden again");
	win.EnableCursorClip(false);
	PumpFrames(2);
	Check(ProbeGrab() == GrabSuccess, "no grab left behind at the end of the scenario");
}

// The child of emergency-restore: hides the cursor (window, root and XFixes
// levers), then dies without any chance to clean up.
void ScenarioEmergencyChild()
{
	LinuxWindow_SetBackendPreference(LinuxBackend::X11);
	WindowConfig cfg = BaseConfig();
	cfg.cursorVisible = false;
	if (!GetSystemWindow().Create(cfg, &g_events))
		_exit(3);
	for (int i = 0; i < 30; ++i) {
		GetSystemWindow().PumpEvents();
		Sleep10ms();
	}
	::raise(SIGKILL);
	_exit(4);   // not reached
}

void ScenarioEmergencyRestore(const char* self)
{
	// The child is a separate process, started before this one opens any X
	// connection: an Xlib connection is never used from both sides of a fork.
	const pid_t pid = fork();
	if (pid < 0)
		Fail("fork failed");
	if (pid == 0) {
		execl("/proc/self/exe", self, "emergency-child", "-x11", static_cast<char*>(nullptr));
		_exit(5);
	}

	g_waiting = "the child to die";
	int status = 0;
	if (waitpid(pid, &status, 0) != pid)
		Fail("waitpid failed");
	Check(WIFSIGNALED(status) && WTERMSIG(status) == SIGKILL, "the child died of SIGKILL (status 0x%x)", status);
	g_waiting = "(between waits)";

	g_chk = XOpenDisplay(nullptr);
	if (!g_chk)
		Fail("the host's own X connection failed");
	RequireXFixes();

	const Window root = DefaultRootWindow(g_chk);
	const int px = DisplayWidth(g_chk, DefaultScreen(g_chk)) / 2;
	const int py = DisplayHeight(g_chk, DefaultScreen(g_chk)) / 2;

	// A 1x1 window with no cursor of its own, at the middle of the screen, made
	// after the child is gone (the server does not re-evaluate the cursor over a
	// window made before a dead client's window left), with the pointer moved onto
	// it: it shows the root's cursor, which is the lever the dead child leaves
	// behind.
	XSetWindowAttributes swa{};
	swa.override_redirect = True;
	const Window observer = XCreateWindow(g_chk, root, px - 20, py - 20, 40, 40, 0, CopyFromParent, InputOutput,
	                                      CopyFromParent, CWOverrideRedirect, &swa);
	XMapRaised(g_chk, observer);
	XSync(g_chk, False);
	XTestFakeMotionEvent(g_chk, -1, px + 60, py, 0);   // away, then onto: a real move
	XTestFakeMotionEvent(g_chk, -1, px, py, 0);
	XSync(g_chk, False);

	SeenCursor before;
	int polls = 0;
	for (; polls < 300; ++polls) {
		Sleep10ms();
		before = ReadCursor();
		if (before.ok)
			break;
	}
	Say("INFO", "the server's cursor image answered after %d ms (ok=%d)", polls * 10, before.ok ? 1 : 0);
	if (!before.ok || !before.transparent) {
		{
			Window rr = 0, ch = 0;
			int qx = 0, qy = 0, wx = 0, wy = 0;
			unsigned mk = 0;
			XQueryPointer(g_chk, root, &rr, &ch, &qx, &qy, &wx, &wy, &mk);
			Say("INFO", "observer at %d,%d; pointer now at %d,%d (window under it %lu, observer %lu)", px, py, qx, qy,
			    static_cast<unsigned long>(ch), static_cast<unsigned long>(observer));
		}
		XDestroyWindow(g_chk, observer);
		Skip("the dead child's root cursor does not show in the server's cursor image over a window at the "
		     "pointer (%dx%d, transparent=%d): this server does not let the effect be seen, so the restore cannot be measured",
		     before.w, before.h, before.transparent ? 1 : 0);
	}
	Check(true, "after the child's death the cursor over the observer window is still transparent (the root cursor outlived it)");

	Linux_EmergencyRestore();
	XSync(g_chk, False);
	PumpFor(0);
	Sleep10ms();
	const SeenCursor after = ReadCursor();
	Check(after.ok && !after.transparent, "after Linux_EmergencyRestore() the cursor over the observer window is not transparent");
	XDestroyWindow(g_chk, observer);
	XSync(g_chk, False);
}

void ScenarioImage()
{
	OpenWindow(BaseConfig());
	ISystemWindow& win = GetSystemWindow();
	RequireXFixes();
	if (CountLogLines("X11Libs: Xcursor", "not available") > 0)
		Skip("libXcursor is not available (the module logged it), so there is no cursor image to read");
	if (!BringPointerInto())
		Skip("the pointer could not be put over the window (warp and XTEST motion both left it outside)");
	PumpFrames(10);

	constexpr int kSize = 16, kHotX = 3, kHotY = 5;
	uint32_t red[kSize * kSize];
	for (uint32_t& p : red)
		p = 0xFFFF0000u;   // premultiplied ARGB, opaque red
	win.SetCursorImage(red, kSize, kSize, kHotX, kHotY);
	PumpFrames(5);
	// Not focus-dependent: the red image shows whether or not the window is focused.

	SeenCursor c = ReadCursor();
	Check(c.ok && c.w == kSize && c.h == kSize, "the server's cursor is %dx%d (got %dx%d)", kSize, kSize, c.w, c.h);
	Check(c.xhot == kHotX && c.yhot == kHotY, "the hotspot is %d,%d (got %d,%d)", kHotX, kHotY, c.xhot, c.yhot);
	Check(c.hotPixel == 0xFFFF0000ul, "the pixel at the hotspot is opaque red (got 0x%lx)", c.hotPixel);

	FocusedStep([&] { win.SetCursorVisible(false); PumpFrames(3); c = ReadCursor(); });
	Check(c.ok && c.transparent, "hiding wins over the image: the cursor is transparent");

	win.SetCursorVisible(true);
	PumpFrames(3);
	c = ReadCursor();
	Check(c.ok && c.w == kSize && c.hotPixel == 0xFFFF0000ul, "showing again returns to the red image (%dx%d, 0x%lx)", c.w, c.h, c.hotPixel);

	win.SetCursorImage(nullptr, 0, 0, 0, 0);
	PumpFrames(3);
	c = ReadCursor();
	Check(c.ok && !c.transparent && c.hotPixel != 0xFFFF0000ul, "nullptr restores the default pointer (not the red image)");

	// The shapes. A theme decides what they look like, so each is only required to
	// differ from the arrow; the last one asked for in a frame counts.
	const SeenCursor arrow = ReadCursor();
	const PointerShape shapes[] = { PointerShape::TextBeam, PointerShape::ResizeH, PointerShape::ResizeV,
	                                PointerShape::Move, PointerShape::ResizeNWSE, PointerShape::ResizeNESW };
	for (PointerShape shape : shapes) {
		win.SetCursorShape(PointerShape::Arrow);
		win.SetCursorShape(shape);
		PumpFrames(3);
		c = ReadCursor();
		Check(c.ok && !c.transparent && c.hash != arrow.hash, "shape %d is shown and is not the arrow (%dx%d)", static_cast<int>(shape), c.w, c.h);
	}
	const unsigned long long nesw = c.hash;
	FocusedStep([&] { win.SetCursorVisible(false); win.SetCursorShape(PointerShape::TextBeam); PumpFrames(3); c = ReadCursor(); });
	Check(c.ok && c.transparent, "a shape set while the cursor is hidden does not show it");
	win.SetCursorVisible(true);
	PumpFrames(3);
	c = ReadCursor();
	Check(c.ok && !c.transparent && c.hash != arrow.hash && c.hash != nesw, "showing again shows the shape set meanwhile");
	win.SetCursorShape(PointerShape::Arrow);
	PumpFrames(3);
	c = ReadCursor();
	Check(c.ok && c.hash == arrow.hash, "PointerShape::Arrow is the default pointer again");
}

// ===========================================================================
// Input scenarios (Task 4.2): keys, text, pointer, relative, focus-loss-releases,
// alt-enter.
//
// Keys and buttons are injected with XTEST from the host's third connection.
// They go to whatever window holds the X focus, so every injection is guarded:
// the window must be focused at that moment (FocusedNow), a step that finds it
// is not is repeated after the host gives the focus back, and a window that
// cannot get the focus makes the scenario SKIP. Whatever was pressed is
// released when the step ends, on every path (ReleaseInjected).
// ===========================================================================
void RequireInjection()
{
	g_inj = XOpenDisplay(nullptr);
	if (!g_inj)
		Skip("the host's input injection connection failed to open");
	int ev = 0, er = 0, maj = 0, min = 0;
	if (!XTestQueryExtension(g_inj, &ev, &er, &maj, &min))
		Skip("the X server has no XTEST extension: input cannot be injected");
}

void InjKey(KeySym sym, bool down)
{
	const unsigned kc = XKeysymToKeycode(g_inj, sym);
	if (!kc)
		Skip("the server's keyboard has no key for keysym 0x%lx", static_cast<unsigned long>(sym));
	g_injBusy = true;
	XTestFakeKeyEvent(g_inj, kc, down ? True : False, 0);
	XSync(g_inj, False);
	g_keyDown[kc] = down;
	g_injBusy = false;
}

void InjButton(unsigned button, bool down)
{
	g_injBusy = true;
	XTestFakeButtonEvent(g_inj, button, down ? True : False, 0);
	XSync(g_inj, False);
	g_buttonDown[button & 15] = down;
	g_injBusy = false;
}

void InjMotion(int x, int y)
{
	g_injBusy = true;
	XTestFakeMotionEvent(g_inj, -1, x, y, 0);
	XSync(g_inj, False);
	g_injBusy = false;
}

// A wait that reports instead of failing: the step's caller decides, because the
// answer may be "the window lost focus meanwhile" and not a defect.
template <class Pred>
bool WaitUntil(const char* what, Pred pred, int ms)
{
	g_waiting = what;
	const auto end = Clock::now() + std::chrono::milliseconds(ms);
	bool ok = true;
	while (!pred()) {
		if (Clock::now() > end) { ok = false; break; }
		GetSystemWindow().PumpEvents();
		Sleep10ms();
	}
	g_waiting = "(between waits)";
	return ok;
}

// Drains what is pending first, so a FocusOut already on its way is seen before
// anything is injected.
bool FocusedNow()
{
	PumpFrames(2);
	return GetSystemWindow().State().focused;
}

// Index of the first event of this kind (and key, and flag when given) at or
// after `from`; -1 when there is none.
int IndexOf(char kind, int64_t key = -1, int flag = -1, size_t from = 0)
{
	const std::vector<InEv>& v = g_events.input;
	for (size_t i = from; i < v.size(); ++i)
		if (v[i].kind == kind && (key < 0 || v[i].key == static_cast<uint32_t>(key)) &&
		    (flag < 0 || v[i].flag == (flag != 0)))
			return static_cast<int>(i);
	return -1;
}

int CountKind(char kind, int64_t key = -1)
{
	int n = 0;
	for (const InEv& e : g_events.input)
		if (e.kind == kind && (key < 0 || e.key == static_cast<uint32_t>(key)))
			++n;
	return n;
}

// Client-area origin on the root and size, from the second connection.
bool ClientBox(int* ox, int* oy, int* w, int* h)
{
	Window c = 0;
	XSync(g_chk, False);
	XTranslateCoordinates(g_chk, g_win, DefaultRootWindow(g_chk), 0, 0, ox, oy, &c);
	return Geometry(w, h);
}

void ScenarioKeys()
{
	OpenWindow(BaseConfig());
	RequireInjection();

	FocusedStep([&] {
		if (!FocusedNow())
			return;
		g_events.input.clear();
		InjKey(XK_F9, true);
		InjKey(XK_F9, false);
		WaitUntil("F9 key down and key up", [] { return IndexOf('U', WKEY_F9) >= 0; }, 3000);
	});
	const int dn = IndexOf('D', WKEY_F9);
	const int up = IndexOf('U', WKEY_F9);
	Check(dn >= 0, "pressing F9 gives OnKeyDown(WKEY_F9)");
	Check(dn >= 0 && !g_events.input[static_cast<size_t>(dn)].flag, "the first press is not a repeat");
	Check(up > dn && dn >= 0, "releasing F9 gives OnKeyUp(WKEY_F9) after the key down");
	Check(CountKind('T') == 0, "F9 produces no text");

	// A key held down: the server's auto-repeat sends further presses with no
	// release between (detectable auto-repeat), and those carry repeat = true.
	FocusedStep([&] {
		if (!FocusedNow())
			return;
		g_events.input.clear();
		InjKey(XK_F9, true);
		WaitUntil("an auto-repeat of the held F9", [] { return CountKind('D', WKEY_F9) >= 2; }, 2500);
		InjKey(XK_F9, false);
		WaitUntil("F9 key up after the hold", [] { return IndexOf('U', WKEY_F9) >= 0; }, 3000);
	});
	const int first = IndexOf('D', WKEY_F9);
	const int second = first >= 0 ? IndexOf('D', WKEY_F9, -1, static_cast<size_t>(first) + 1) : -1;
	if (second >= 0)
		Check(g_events.input[static_cast<size_t>(second)].flag && !g_events.input[static_cast<size_t>(first)].flag,
		      "a press of a key already down is reported with repeat = true");
	else
		Say("INFO", "this server sent no auto-repeat for a key held 2.5 s through XTEST; "
		            "the repeat flag was not exercised");
}

void ScenarioText()
{
	OpenWindow(BaseConfig());
	RequireInjection();

	auto typeKey = [&](KeySym mod, KeySym key, int pressedKeyWkey) {
		FocusedStep([&] {
			if (!FocusedNow())
				return;
			g_events.input.clear();
			if (mod) InjKey(mod, true);
			InjKey(key, true);
			InjKey(key, false);
			if (mod) InjKey(mod, false);
			WaitUntil("the typed key's key up", [&] { return IndexOf('U', pressedKeyWkey) >= 0; }, 3000);
			PumpFrames(3);
		});
	};

	typeKey(0, XK_a, WKEY_A);
	Check(IndexOf('D', WKEY_A) >= 0, "the key a gives OnKeyDown(WKEY_A)");
	Check(CountKind('T') == 1 && IndexOf('T', 0x61) >= 0, "the key a gives OnTextInput(0x61) once (%d text events)", CountKind('T'));
	Check(IndexOf('D', WKEY_A) < IndexOf('T', 0x61), "the key down comes before the text");

	typeKey(XK_Shift_L, XK_a, WKEY_A);
	Check(CountKind('T') == 1 && IndexOf('T', 0x41) >= 0, "shift+a gives OnTextInput(0x41) once (%d text events)", CountKind('T'));

	typeKey(XK_Control_L, XK_a, WKEY_A);
	Check(IndexOf('D', WKEY_A) >= 0 && CountKind('T') == 0, "control+a gives the key down and no text (%d text events)", CountKind('T'));

	typeKey(0, XK_Escape, WKEY_ESCAPE);
	Check(IndexOf('D', WKEY_ESCAPE) >= 0 && CountKind('T') == 0, "Escape gives the key down and no text (%d text events)", CountKind('T'));

	typeKey(0, XK_Tab, WKEY_TAB);
	Check(IndexOf('D', WKEY_TAB) >= 0 && CountKind('T') == 0, "Tab gives the key down and no text (%d text events)", CountKind('T'));
}

void ScenarioPointer()
{
	OpenWindow(BaseConfig());
	RequireInjection();

	int ox = 0, oy = 0, w = 0, h = 0;
	if (!ClientBox(&ox, &oy, &w, &h) || w <= 0 || h <= 0)
		Fail("could not read the client box from the server");
	const int cx = w / 2, cy = h / 2;
	const int sw = DisplayWidth(g_chk, 0), sh = DisplayHeight(g_chk, 0);

	// A point outside the client area and on the screen, so the move to the
	// center is a real entry.
	const int cand[4][2] = { { ox + w + 12, oy + cy }, { ox - 12, oy + cy }, { ox + cx, oy + h + 12 }, { ox + cx, oy - 12 } };
	int outX = -1, outY = -1;
	for (const auto& p : cand)
		if (p[0] >= 0 && p[1] >= 0 && p[0] < sw && p[1] < sh) { outX = p[0]; outY = p[1]; break; }
	if (outX < 0)
		Skip("no point outside the window lies on the screen (%dx%d), so an entry cannot be made", sw, sh);

	InjMotion(outX, outY);
	PumpFor(250);
	g_events.input.clear();

	InjMotion(ox + cx, oy + cy);
	const bool arrived = WaitUntil("pointer hover and move at the client center",
	                               [] { return IndexOf('H', -1, 1) >= 0 && IndexOf('M') >= 0; }, 3000);
	if (!arrived && !PointerInWindow())
		Skip("the server did not put the pointer over the window (XTEST motion left it elsewhere)");
	Check(IndexOf('H', -1, 1) >= 0, "moving the pointer into the window gives OnPointerHover(true)");
	int lastMove = -1;
	for (size_t i = 0; i < g_events.input.size(); ++i)
		if (g_events.input[i].kind == 'M')
			lastMove = static_cast<int>(i);
	Check(lastMove >= 0 && std::abs(g_events.input[static_cast<size_t>(lastMove)].x - cx) <= 1 &&
	      std::abs(g_events.input[static_cast<size_t>(lastMove)].y - cy) <= 1,
	      "OnPointerMove reaches the client center %d,%d within 1 px (got %d,%d)", cx, cy,
	      lastMove >= 0 ? g_events.input[static_cast<size_t>(lastMove)].x : -1,
	      lastMove >= 0 ? g_events.input[static_cast<size_t>(lastMove)].y : -1);

	// Buttons the XTEST pointer has: wheel and extra buttons only where it has them.
	unsigned char map[32];
	const int nButtons = XGetPointerMapping(g_inj, map, 32);
	Say("INFO", "the server's XTEST pointer has %d buttons", nButtons);

	auto click = [&](unsigned button, char waitKind) {
		g_events.input.clear();
		InjButton(button, true);
		InjButton(button, false);
		WaitUntil("the click to arrive", [&] { return IndexOf(waitKind) >= 0; }, 3000);
		PumpFrames(3);
	};

	click(1, 'B');
	{
		const int p = IndexOf('B', static_cast<int64_t>(PointerButton::Left), 1);
		const int r = IndexOf('B', static_cast<int64_t>(PointerButton::Left), 0);
		Check(p >= 0, "button 1 down gives OnPointerButton(Left, true)");
		Check(r > p && p >= 0, "button 1 up gives OnPointerButton(Left, false) after the press");
		Check(p >= 0 && std::abs(g_events.input[static_cast<size_t>(p)].x - cx) <= 1 &&
		      std::abs(g_events.input[static_cast<size_t>(p)].y - cy) <= 1, "the press carries the client position");
	}

	click(2, 'B');
	Check(IndexOf('B', static_cast<int64_t>(PointerButton::Middle), 1) >= 0 &&
	      IndexOf('B', static_cast<int64_t>(PointerButton::Middle), 0) >= 0, "button 2 is Middle, press and release");

	click(3, 'B');
	Check(IndexOf('B', static_cast<int64_t>(PointerButton::Right), 1) >= 0 &&
	      IndexOf('B', static_cast<int64_t>(PointerButton::Right), 0) >= 0, "button 3 is Right, press and release");

	if (nButtons >= 5) {
		click(4, 'W');
		Check(CountKind('W') == 1 && g_events.input[static_cast<size_t>(IndexOf('W'))].a == 0.0 &&
		      g_events.input[static_cast<size_t>(IndexOf('W'))].b == 1.0, "button 4 gives OnPointerWheel(0, 1), on the press only");
		Check(CountKind('B') == 0, "a wheel button is not a pointer button");
		click(5, 'W');
		Check(CountKind('W') == 1 && g_events.input[static_cast<size_t>(IndexOf('W'))].b == -1.0, "button 5 gives OnPointerWheel(0, -1)");
	} else {
		Say("INFO", "wheel buttons 4 and 5 not exercised: the injection pointer has %d buttons", nButtons);
	}
	if (nButtons >= 7) {
		click(6, 'W');
		Check(CountKind('W') == 1 && g_events.input[static_cast<size_t>(IndexOf('W'))].a == -1.0 &&
		      g_events.input[static_cast<size_t>(IndexOf('W'))].b == 0.0, "button 6 gives OnPointerWheel(-1, 0)");
		click(7, 'W');
		Check(CountKind('W') == 1 && g_events.input[static_cast<size_t>(IndexOf('W'))].a == 1.0, "button 7 gives OnPointerWheel(1, 0)");
	} else {
		Say("INFO", "wheel buttons 6 and 7 not exercised: the injection pointer has %d buttons", nButtons);
	}
	if (nButtons >= 9) {
		click(8, 'B');
		Check(IndexOf('B', static_cast<int64_t>(PointerButton::X1), 1) >= 0 &&
		      IndexOf('B', static_cast<int64_t>(PointerButton::X1), 0) >= 0, "button 8 is X1, press and release");
		click(9, 'B');
		Check(IndexOf('B', static_cast<int64_t>(PointerButton::X2), 1) >= 0 &&
		      IndexOf('B', static_cast<int64_t>(PointerButton::X2), 0) >= 0, "button 9 is X2, press and release");
	} else {
		Say("INFO", "buttons 8 and 9 (X1, X2) not exercised: the injection pointer has %d buttons", nButtons);
	}

	// Leaving gives hover false.
	g_events.input.clear();
	InjMotion(outX, outY);
	WaitUntil("the pointer to leave", [] { return IndexOf('H', -1, 0) >= 0; }, 3000);
	Check(IndexOf('H', -1, 0) >= 0, "moving the pointer out of the window gives OnPointerHover(false)");
}

void ScenarioRelative()
{
	OpenWindow(BaseConfig());
	RequireInjection();
	if (!X11Libs_Get(g_chk).xi2)
		Skip("the module has no XInput2 here (library or server extension missing), so no raw motion is sent");
	if (CountLogLines("raw motion", "XInput2") == 0)
		Fail("the module logged no line saying raw motion is selected");

	BringPointerInto();
	double sum = 0;
	int events = 0;
	FocusedStep([&] {
		if (!FocusedNow())
			return;
		g_events.input.clear();
		for (int i = 0; i < 3; ++i) {
			g_injBusy = true;
			XTestFakeRelativeMotionEvent(g_inj, 5, 0, 0);
			XSync(g_inj, False);
			g_injBusy = false;
			PumpFrames(2);
		}
		WaitUntil("raw motion events", [] { return CountKind('R') >= 1; }, 3000);
		PumpFrames(5);
		sum = 0;
		events = CountKind('R');
		for (const InEv& e : g_events.input)
			if (e.kind == 'R')
				sum += e.a;
	});
	// Put the pointer back where it was.
	g_injBusy = true;
	XTestFakeRelativeMotionEvent(g_inj, -15, 0, 0);
	XSync(g_inj, False);
	g_injBusy = false;
	PumpFrames(3);

	Say("INFO", "%d raw motion events, dx sum %.1f", events, sum);
	Check(events >= 1, "XTEST relative motion gives OnPointerRelative");
	Check(sum > 0, "the summed dx of three +5 steps is positive (%.1f)", sum);
}

void ScenarioFocusLossReleases()
{
	OpenWindow(BaseConfig());
	RequireInjection();
	const bool pointerIn = BringPointerInto();

	bool buttonDown = false;
	FocusedStep([&] {
		ReleaseInjected();
		if (!FocusedNow())
			return;
		g_events.input.clear();
		InjKey(XK_a, true);
		WaitUntil("the held key to arrive", [] { return IndexOf('D', WKEY_A) >= 0; }, 3000);
		buttonDown = false;
		if (pointerIn) {
			InjButton(1, true);
			buttonDown = WaitUntil("the held button to arrive", [] { return IndexOf('B', -1, 1) >= 0; }, 3000);
		}
	});
	Check(IndexOf('D', WKEY_A) >= 0, "key a is down before the focus goes");

	// Focus to the root window: the window gets FocusOut while a is held.
	XSetInputFocus(g_chk, DefaultRootWindow(g_chk), RevertToNone, CurrentTime);
	XSync(g_chk, False);
	const bool lost = WaitUntil("the focus loss", [] { return IndexOf('F', -1, 0) >= 0; }, 3000);
	ReleaseInjected();   // the keys and the button leave the server's tables now
	Check(lost, "the window reports the focus loss");
	const int up = IndexOf('U', WKEY_A);
	const int focus = IndexOf('F', -1, 0);
	Check(up >= 0, "the held key a is reported released on focus loss");
	Check(up >= 0 && focus >= 0 && up < focus, "OnKeyUp(WKEY_A) comes before OnFocusChanged(false)");
	Check(CountKind('U', WKEY_A) == 1, "the key is released once only (%d key ups)", CountKind('U', WKEY_A));
	if (buttonDown) {
		const int br = IndexOf('B', static_cast<int64_t>(PointerButton::Left), 0);
		Check(br >= 0 && focus >= 0 && br < focus, "the held Left button is released before OnFocusChanged(false)");
		Check(CountKind('B') == 2, "the real release after the focus loss is not reported twice (%d button events)", CountKind('B'));
	} else {
		Say("INFO", "the held-button release was not exercised: the pointer is not over the window");
	}
}

void ScenarioAltEnter()
{
	OpenWindow(BaseConfig());
	RequireInjection();
	ISystemWindow& win = GetSystemWindow();

	const bool startFs = win.State().fullscreen;
	FocusedStep([&] {
		if (win.State().fullscreen != startFs)
			return;
		if (!FocusedNow())
			return;
		g_events.input.clear();
		InjKey(XK_Alt_L, true);
		InjKey(XK_Return, true);
		InjKey(XK_Return, false);
		InjKey(XK_Alt_L, false);
		WaitUntil("fullscreen to toggle", [&] { return win.State().fullscreen != startFs; }, 3000);
		PumpFrames(3);
	});
	Check(win.State().fullscreen != startFs, "Alt+Enter toggles State().fullscreen (%d -> %d)", startFs, win.State().fullscreen);
	Check(IndexOf('D', WKEY_RETURN) < 0, "the program is not told of the Enter that Alt+Enter consumed");
	Check(IndexOf('U', WKEY_RETURN) < 0, "no key up for the consumed Enter either");
	Check(CountKind('T') == 0, "no text for Alt+Enter");
	Check(IndexOf('D', WKEY_LMENU) >= 0, "the Alt key itself is delivered (WKEY_LMENU)");
}

// ===========================================================================
// Wayland scenarios (Task 5.1): run with -wayland, registered as wl_<name>.
//
// There is no second connection here and no injection: Wayland gives a client
// no way to move the pointer, press a key or close another client's window. What
// is checked is what the window reports through State() and the callbacks, and
// what the module logs. A compositor that will not do something (fullscreen,
// say) gets a SKIP with the reason, never a pass.
// ===========================================================================
// The "Display backend:" line and the single environment line (Task 6.1).
constexpr bool kCheckSessionLines = true;

#ifdef SHARED_WINDOW_HAVE_WAYLAND

// The framebuffer is ceil(round(pixels / scale) * scale): a fractional scale
// moves a size by up to ceil(scale) pixels.
int WlTol() { return static_cast<int>(std::ceil(GetSystemWindow().DpiScale())) + 1; }
bool Near(int got, int want) { return std::abs(got - want) <= WlTol(); }

void OpenWindowWl(const WindowConfig& cfg)
{
	Window_SetLogCallback(LogCallback);
	g_waiting = "Create";
	if (!GetSystemWindow().Create(cfg, &g_events))
		Fail("ISystemWindow::Create returned false");
	if (LinuxWindow_ActiveBackend() != LinuxBackend::Wayland) {
		// The module said why it did not make a Wayland window: that is the
		// environment, not a failure. Without that line it is a failure.
		for (const std::string& line : g_log)
			if (line.find("falling back to X11") != std::string::npos)
				Skip("no Wayland window in this environment: %s", line.c_str());
		Fail("Wayland was asked for, no fallback was logged, and the active backend is not Wayland");
	}
	Check(true, "active backend is Wayland");
	Check(GetSystemWindow().NativeHandle() != nullptr, "NativeHandle() is the wl_surface");
	Check(LinuxWindow_X11Display() == nullptr && LinuxWindow_X11Window() == 0, "no X11 handles on Wayland");
	PumpFor(400);   // the compositor may still be configuring it
}

void CloseWindowWl() { GetSystemWindow().Destroy(); }

void ScenarioWlCreate()
{
	OpenWindowWl(BaseConfig());
	ISystemWindow& win = GetSystemWindow();
	const WindowState& st = win.State();

	Check(Near(win.ClientWidth(), kReqW) && Near(win.ClientHeight(), kReqH),
	      "client size %dx%d is the request %dx%d (scale %.3f)", win.ClientWidth(), win.ClientHeight(), kReqW, kReqH, win.DpiScale());
	Check(st.clientWidth == win.ClientWidth() && st.clientHeight == win.ClientHeight(), "State() agrees with ClientWidth/Height");
	Check(g_events.resizeCount == 0, "no OnResize for the size the window was created with (got %d)", g_events.resizeCount);
	Check(!st.fullscreen && !st.minimized, "State() is windowed and not minimized");
	Check(win.DpiScale() > 0.0f, "DpiScale() is positive (%.3f)", win.DpiScale());
	Check(st.windowedRect.left == 0 && st.windowedRect.top == 0 &&
	      st.windowedRect.width() == st.clientWidth && st.windowedRect.height() == st.clientHeight,
	      "windowedRect is {0, 0, w, h} of the windowed size (%d,%d,%d,%d)", st.windowedRect.left, st.windowedRect.top,
	      st.windowedRect.right, st.windowedRect.bottom);
	Check(win.Presentation() != nullptr, "Presentation() is available");

	// The first log lines name the backend, then the environment, once.
	if (kCheckSessionLines) {
	Check(g_log.size() >= 2 && g_log[0].rfind("Display backend: Wayland", 0) == 0,
	      "the first log line is \"Display backend: Wayland (...)\" (got \"%s\")", g_log.empty() ? "" : g_log[0].c_str());
	Check(g_log.size() >= 2 && g_log[1].find("XDG_SESSION_TYPE") != std::string::npos &&
	      g_log[1].find("XDG_CURRENT_DESKTOP") != std::string::npos && g_log[1].find("WAYLAND_DISPLAY") != std::string::npos,
	      "the second is the environment line (got \"%s\")", g_log.size() > 1 ? g_log[1].c_str() : "");
	Check(CountLogLines("XDG_SESSION_TYPE") == 1, "exactly one environment line (got %d)", CountLogLines("XDG_SESSION_TYPE"));
	}
	Check(CountLogLines("WaylandWindow: capabilities") == 1, "the compositor's capabilities are logged once");

	win.SetTitle("T\xC3\xABst 2");   // no readback exists on Wayland; it must not fail
	Check(win.PumpEvents(), "PumpEvents is true");
}

void ScenarioWlResize()
{
	OpenWindowWl(BaseConfig());
	ISystemWindow& win = GetSystemWindow();
	const int baseline = g_events.resizeCount;

	const int newW = 800, newH = 500;
	Check(LinuxWindow_RequestClientSize(newW, newH), "LinuxWindow_RequestClientSize(%d, %d) accepted", newW, newH);
	WaitFor("OnResize with the new size (pixels)", [&] { return g_events.resizeCount > baseline && Near(g_events.lastW, newW) && Near(g_events.lastH, newH); });
	PumpFor(300);
	Check(Near(g_events.lastW, newW) && Near(g_events.lastH, newH), "OnResize carried %dx%d pixels", g_events.lastW, g_events.lastH);
	Check(win.State().clientWidth == g_events.lastW && win.State().clientHeight == g_events.lastH,
	      "State() is %dx%d, the size OnResize last reported", win.State().clientWidth, win.State().clientHeight);
	Check(win.ClientWidth() == g_events.lastW && win.ClientHeight() == g_events.lastH, "ClientWidth/Height agree");
	Check(win.State().windowedRect.width() == win.State().clientWidth && win.State().windowedRect.height() == win.State().clientHeight,
	      "windowedRect follows the windowed size");

	// A request for the size it already has is not a resize.
	const int before = g_events.resizeCount;
	LinuxWindow_RequestClientSize(win.ClientWidth(), win.ClientHeight());
	PumpFor(300);
	Check(g_events.resizeCount == before, "asking for the current size sends no OnResize");
}

void ScenarioWlFullscreen()
{
	// A real program presents frames, and a compositor treats a toplevel that has
	// never attached a buffer as not yet mapped (it may sit on a state change until
	// it is). So the window gets a GL context and swaps every frame, when EGL can
	// make one; without it the scenario runs on the bare window.
	LinuxGlRequest req;
	LinuxWindow_RequestGl(req);
	OpenWindowWl(BaseConfig());
	ISystemWindow& win = GetSystemWindow();
	const bool gl = LinuxGl_CreateContext() && LinuxGl_MakeCurrent();
	Say("INFO", "frames are %s", gl ? "presented through EGL" : "not presented (no EGL context): the window has no buffer");
	if (gl)
		LinuxGl_SetSwapInterval(0);   // the host is not paced by the compositor's frame callbacks
	auto frame = [&] {
		win.PumpEvents();
		if (gl && win.Presentation())
			win.Presentation()->SwapBuffers();
		Sleep10ms();
	};
	for (int i = 0; i < 8; ++i)
		frame();
	const int w0 = win.ClientWidth(), h0 = win.ClientHeight();

	win.SetFullscreen(true);
	Check(win.State().fullscreen, "State().fullscreen true right after SetFullscreen(true)");
	// The compositor answers with a configure; "honored" is the window growing.
	bool grew = false;
	g_waiting = "the compositor to make the window fullscreen (3 s)";
	const auto end = Clock::now() + std::chrono::seconds(3);
	while (Clock::now() < end) {
		frame();
		if (win.ClientWidth() > w0 || win.ClientHeight() > h0) { grew = true; break; }
	}
	g_waiting = "(between waits)";
	if (!grew)
		Skip("the compositor did not make the window fullscreen within 3 s (Weston under WSLg may refuse): the request was accepted and published, "
		     "and the module's reconcile is the behavior under test");
	for (int i = 0; i < 8; ++i)
		frame();
	Check(win.State().fullscreen, "State().fullscreen is still true after the compositor answered");
	Check(g_events.resizeCount >= 1 && g_events.lastW == win.ClientWidth() && g_events.lastH == win.ClientHeight(),
	      "OnResize reported the fullscreen size %dx%d", g_events.lastW, g_events.lastH);

	win.SetFullscreen(false);
	Check(!win.State().fullscreen, "State().fullscreen false right after SetFullscreen(false)");
	g_waiting = "the windowed size to come back (3 s)";
	const auto back = Clock::now() + std::chrono::seconds(3);
	while (Clock::now() < back && !(Near(win.ClientWidth(), w0) && Near(win.ClientHeight(), h0)))
		frame();
	g_waiting = "(between waits)";
	if (CountLogLines("was not honored") > 0)
		Skip("the compositor did not leave fullscreen when asked (%s): it answered the request to enter and ignored the request to leave; "
		     "the module reverted its published state to the window's, as designed", g_log.back().c_str());
	for (int i = 0; i < 8; ++i)
		frame();
	Check(!win.State().fullscreen, "State().fullscreen stays false");
	Check(Near(win.ClientWidth(), w0) && Near(win.ClientHeight(), h0), "back at the windowed size %dx%d (got %dx%d)", w0, h0, win.ClientWidth(), win.ClientHeight());

	const int before = g_events.resizeCount;
	win.SetFullscreen(false);
	for (int i = 0; i < 12; ++i)
		frame();
	Check(g_events.resizeCount == before, "SetFullscreen(false) when windowed does nothing");
}

// WindowConfig::fullscreen: the window is asked for fullscreen at Create, with the
// starting output as the hint.
void ScenarioWlFullscreenStart()
{
	LinuxGlRequest req;
	LinuxWindow_RequestGl(req);
	WindowConfig cfg = BaseConfig();
	cfg.fullscreen = true;
	Window_SetLogCallback(LogCallback);
	OpenWindowWl(cfg);
	ISystemWindow& win = GetSystemWindow();
	Check(win.State().fullscreen, "State().fullscreen is true from Create on");
	const bool gl = LinuxGl_CreateContext() && LinuxGl_MakeCurrent();
	if (gl)
		LinuxGl_SetSwapInterval(0);
	bool grew = false;
	g_waiting = "the compositor to make the window fullscreen (3 s)";
	const auto end = Clock::now() + std::chrono::seconds(3);
	while (Clock::now() < end) {
		win.PumpEvents();
		if (gl && win.Presentation())
			win.Presentation()->SwapBuffers();
		Sleep10ms();
		if (win.ClientWidth() > kReqW || win.ClientHeight() > kReqH) { grew = true; break; }
	}
	g_waiting = "(between waits)";
	if (!grew)
		Skip("the compositor did not make the window fullscreen within 3 s%s", gl ? "" : " (and no EGL context gave it a buffer)");
	Check(win.State().fullscreen, "State().fullscreen is still true");
	Check(g_events.resizeCount >= 1, "OnResize reported the fullscreen size %dx%d", g_events.lastW, g_events.lastH);
	Check(CountLogLines("fullscreen on") >= 1, "the log says fullscreen was requested");
}

void ScenarioWlClose()
{
	OpenWindowWl(BaseConfig());
	ISystemWindow& win = GetSystemWindow();
	// What can be checked: the quit path the close handler ends in.
	win.RequestQuit(42);
	Check(win.ExitCode() == 42, "ExitCode() is 42 after RequestQuit(42)");
	Check(!win.PumpEvents(), "PumpEvents is false after RequestQuit");
	if (g_failures)
		Fail("%d check(s) failed", g_failures);
	Skip("Wayland gives a client no way to inject a close request into its own window; the X11 run covers OnCloseRequested "
	     "and the quit path, the quit path itself passed above");
}

void ScenarioWlGl()
{
	LinuxGlRequest req;
	req.major = 3; req.minor = 3; req.coreProfile = true; req.depthBits = 24; req.stencilBits = 8; req.samples = 0;
	LinuxWindow_RequestGl(req);
	OpenWindowWl(BaseConfig());
	ISystemWindow& win = GetSystemWindow();

	if (!LinuxGl_CreateContext())
		Skip("EGL could not make a 3.3 core context with 24 depth and 8 stencil bits here (see the log above)");
	Check(true, "LinuxGl_CreateContext() succeeded");
	Check(LinuxGl_MakeCurrent(), "LinuxGl_MakeCurrent() succeeded");

	using PFNGetString = const unsigned char* (*)(unsigned);
	using PFNGetIntegerv = void (*)(unsigned, int*);
	using PFNGetFbAttach = void (*)(unsigned, unsigned, unsigned, int*);
	PFNGetString glGetStringFn = reinterpret_cast<PFNGetString>(LinuxGl_GetProcAddress("glGetString"));
	Check(glGetStringFn != nullptr, "LinuxGl_GetProcAddress(\"glGetString\") is non-null");
	if (glGetStringFn) {
		const unsigned char* version = glGetStringFn(0x1F02 /* GL_VERSION */);
		Check(version != nullptr, "glGetString(GL_VERSION) is non-null (%s)", version ? reinterpret_cast<const char*>(version) : "null");
		PFNGetIntegerv glGetIntegervFn = reinterpret_cast<PFNGetIntegerv>(LinuxGl_GetProcAddress("glGetIntegerv"));
		if (glGetIntegervFn) {
			int major = 0, minor = 0;
			glGetIntegervFn(0x821B /* GL_MAJOR_VERSION */, &major);
			glGetIntegervFn(0x821C /* GL_MINOR_VERSION */, &minor);
			Check(major > 3 || (major == 3 && minor >= 3), "the context is 3.3 or newer (%d.%d)", major, minor);
		}
		// The depth and stencil the config really has: the GlRequirements fields' first live use.
		PFNGetFbAttach glGetFbAttach = reinterpret_cast<PFNGetFbAttach>(LinuxGl_GetProcAddress("glGetFramebufferAttachmentParameteriv"));
		if (glGetFbAttach) {
			int depth = -1, stencil = -1;
			glGetFbAttach(0x8D40 /* GL_FRAMEBUFFER */, 0x1801 /* GL_DEPTH */, 0x8216 /* ..._DEPTH_SIZE */, &depth);
			glGetFbAttach(0x8D40, 0x1802 /* GL_STENCIL */, 0x8217 /* ..._STENCIL_SIZE */, &stencil);
			Check(depth >= 24, "the default framebuffer has at least the 24 depth bits asked for (%d)", depth);
			Check(stencil >= 8, "and at least the 8 stencil bits (%d)", stencil);
		}
	}

	LinuxGl_SetSwapInterval(0);
	LinuxGl_SetSwapInterval(1);
	LinuxGl_SetSwapInterval(0);
	Check(CountLogLines("setSwapInterval") == 0, "setSwapInterval(0, 1, 0) raised no error (the module logs one line per failure)");

	IPresentSurface* surface = win.Presentation();
	Check(surface != nullptr, "Presentation() is available");
	if (surface) {
		int dw = 0, dh = 0;
		surface->GetDrawableSize(&dw, &dh);
		Check(dw == win.ClientWidth() && dh == win.ClientHeight(), "GetDrawableSize is the client size in pixels (%dx%d)", dw, dh);
		for (int i = 0; i < 3; ++i) {
			surface->SwapBuffers();
			PumpFor(30);
		}
		Check(true, "three SwapBuffers calls returned");
	}
	LinuxGl_DestroyContext();
	Check(true, "LinuxGl_DestroyContext() returned");

	// Informational: a multisampled config. Whether the driver has one is not the module's business.
	req.samples = 4;
	LinuxWindow_RequestGl(req);
	const bool msaa = LinuxGl_CreateContext();
	Say("INFO", "a second context with 4 samples: %s", msaa ? "created" : "refused by EGL (no multisampled config)");
	if (msaa)
		LinuxGl_DestroyContext();
}

void ScenarioWlVulkan()
{
	void* loader = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
	if (!loader)
		Skip("no Vulkan loader (libvulkan.so.1 not found)");

	using PFNVoid = void (*)();
	using PFNGipa = PFNVoid (*)(void*, const char*);
	using PFNEnumExt = int (*)(const char*, unsigned*, VkExtensionPropertiesLocal*);
	using PFNCreateInstance = int (*)(const VkInstanceCreateInfoLocal*, const void*, void**);
	using PFNDestroyInstance = void (*)(void*, const void*);
	using PFNDestroySurface = void (*)(void*, unsigned long long, const void*);

	PFNGipa gipa = reinterpret_cast<PFNGipa>(dlsym(loader, "vkGetInstanceProcAddr"));
	if (!gipa)
		Skip("libvulkan.so.1 has no vkGetInstanceProcAddr");
	PFNEnumExt enumExt = reinterpret_cast<PFNEnumExt>(gipa(nullptr, "vkEnumerateInstanceExtensionProperties"));
	PFNCreateInstance createInstance = reinterpret_cast<PFNCreateInstance>(gipa(nullptr, "vkCreateInstance"));
	if (!enumExt || !createInstance)
		Skip("the Vulkan loader would not give vkCreateInstance");

	OpenWindowWl(BaseConfig());
	IPresentSurface* surface = GetSystemWindow().Presentation();
	Check(surface != nullptr, "Presentation() is available");
	if (!surface)
		Exit(1);

	uint32_t count = 0;
	const char* const* exts = surface->RequiredVkInstanceExtensions(&count);
	Check(exts && count == 2 && std::strcmp(exts[0], "VK_KHR_surface") == 0 && std::strcmp(exts[1], "VK_KHR_wayland_surface") == 0,
	      "RequiredVkInstanceExtensions is VK_KHR_surface, VK_KHR_wayland_surface (count %u)", count);

	unsigned have = 0;
	enumExt(nullptr, &have, nullptr);
	std::vector<VkExtensionPropertiesLocal> props(have);
	if (have) enumExt(nullptr, &have, props.data());
	for (uint32_t i = 0; i < count; ++i) {
		bool found = false;
		for (unsigned j = 0; j < have; ++j)
			if (std::strcmp(props[j].extensionName, exts[i]) == 0) found = true;
		if (!found)
			Skip("the Vulkan instance does not offer %s (no ICD with Wayland presentation)", exts[i]);
	}

	VkInstanceCreateInfoLocal ici{};
	ici.sType = 1;
	ici.enabledExtensionCount = count;
	ici.ppEnabledExtensionNames = exts;
	void* instance = nullptr;
	const int r = createInstance(&ici, nullptr, &instance);
	if (r != 0 || !instance)
		Skip("vkCreateInstance failed (VkResult %d): no usable Vulkan ICD", r);

	unsigned long long vkSurface = 0;
	const bool ok = surface->CreateVkSurface(instance, &vkSurface);
	Check(ok, "CreateVkSurface() returned true");
	Check(vkSurface != 0, "the surface handle is non-null");
	int dw = 0, dh = 0;
	surface->GetDrawableSize(&dw, &dh);
	Check(dw == GetSystemWindow().ClientWidth() && dh == GetSystemWindow().ClientHeight(), "GetDrawableSize is the client size in pixels (%dx%d)", dw, dh);

	PFNDestroySurface destroySurface = reinterpret_cast<PFNDestroySurface>(gipa(instance, "vkDestroySurfaceKHR"));
	if (ok && destroySurface) destroySurface(instance, vkSurface, nullptr);
	PFNDestroyInstance destroyInstance = reinterpret_cast<PFNDestroyInstance>(gipa(instance, "vkDestroyInstance"));
	if (destroyInstance) destroyInstance(instance, nullptr);
}

// Hide, confine and the custom cursor, as far as the program can see them. The
// pointer is wherever the user left it, so a grant of the confine is not judged;
// the state machine's answers and the logged requests are.
void ScenarioWlCursor()
{
	{
		WindowConfig cfg = BaseConfig();
		cfg.cursorVisible = false;
		OpenWindowWl(cfg);
		ISystemWindow& win = GetSystemWindow();
		win.SetCursorVisible(true);
		win.SetCursorVisible(false);
		win.EnableCursorClip(true);
		win.ForceCursorClipUpdate();
		PumpFor(200);
		Check(CountLogLines("confine requested") + CountLogLines("confine deferred") + CountLogLines("confine request unsupported") >= 1,
		      "enabling the clip made a confine request (requested, deferred or unsupported is logged)");
		win.EnableCursorClip(false);
		Check(!win.State().cursorClipped, "State().cursorClipped is false once the clip is off");

		// The image: copied, premultiplied ARGB.
		uint32_t px[32 * 32];
		for (uint32_t& p : px) p = 0xFFFF0000u;
		win.SetCursorImage(px, 32, 32, 3, 3);
		Check(CountLogLines("custom cursor image 32x32") == 1, "SetCursorImage logged the 32x32 image once");
		win.SetCursorImage(nullptr, 0, 0, 0, 0);
		Check(CountLogLines("default pointer restored") == 1, "SetCursorImage(nullptr) restored the default pointer");
		static uint32_t big[300 * 300];
		win.SetCursorImage(big, 300, 300, 0, 0);
		Check(CountLogLines("cursor image", "not accepted") == 1, "a 300x300 image is refused with one log line (256 is the limit)");
		// Nobody but the compositor can see the shape; this runs every request.
		for (PointerShape shape : { PointerShape::TextBeam, PointerShape::ResizeH, PointerShape::ResizeV, PointerShape::Move,
		                            PointerShape::ResizeNWSE, PointerShape::ResizeNESW, PointerShape::Arrow }) {
			win.SetCursorShape(shape);
			PumpFor(20);
		}
		Check(win.PumpEvents(), "the connection is still alive after every cursor shape");
		win.SetMousePos(10, 10);
		win.SetMousePos(20, 20);
		Check(CountLogLines("SetMousePos is not supported") == 1, "SetMousePos is a no-op with one log line");
		PumpFor(100);
		CloseWindowWl();
	}
	{
		g_log.clear();
		WindowConfig cfg = BaseConfig();
		cfg.cursorClipAllowed = false;
		OpenWindowWl(cfg);
		ISystemWindow& win = GetSystemWindow();
		win.EnableCursorClip(true);
		win.ForceCursorClipUpdate();
		PumpFor(200);
		Check(!win.State().cursorClipped, "cursorClipAllowed=false: never confined");
		Check(CountLogLines("confine requested") == 0 && CountLogLines("confine deferred") == 0, "and no confine was even requested");
	}
}

// min and max sizes (setMinSize before setMaxSize), the first live use.
void ScenarioWlHints()
{
	{
		WindowConfig c = BaseConfig();
		c.minClientWidth = 400;
		c.minClientHeight = 300;
		OpenWindowWl(c);
		ISystemWindow& win = GetSystemWindow();
		LinuxWindow_RequestClientSize(200, 150);
		PumpFor(500);
		Say("INFO", "asked for 200x150 with a minimum of 400x300: the window is %dx%d", win.ClientWidth(), win.ClientHeight());
		Check(win.ClientWidth() >= 400 - WlTol() && win.ClientHeight() >= 300 - WlTol(), "the minimum holds");
		LinuxWindow_RequestClientSize(1000, 700);
		PumpFor(500);
		Say("INFO", "asked for 1000x700, resizable: the window is %dx%d", win.ClientWidth(), win.ClientHeight());
		Check(win.ClientWidth() > kReqW && win.ClientHeight() > kReqH, "a resizable window can grow");
		CloseWindowWl();
	}
	{
		g_log.clear();
		WindowConfig c = BaseConfig();
		c.resizable = false;
		OpenWindowWl(c);
		ISystemWindow& win = GetSystemWindow();
		const int w0 = win.ClientWidth(), h0 = win.ClientHeight();
		LinuxWindow_RequestClientSize(900, 600);
		PumpFor(500);
		Say("INFO", "asked for 900x600 with resizable=false: the window is %dx%d (was %dx%d)", win.ClientWidth(), win.ClientHeight(), w0, h0);
		Check(Near(win.ClientWidth(), w0) && Near(win.ClientHeight(), h0), "a fixed-size window keeps its size");
	}
}
#endif // SHARED_WINDOW_HAVE_WAYLAND

// A Wayland preference with no compositor to reach: the window must come up on X11,
// the log must say so, and ActiveBackend must report X11.
void ScenarioWaylandFallback()
{
	setenv("WAYLAND_DISPLAY", "does-not-exist", 1);
	unsetenv("SHARED_WINDOW_BACKEND");
	LinuxWindow_SetBackendPreference(LinuxBackend::Wayland);
	{
		Display* probe = XOpenDisplay(nullptr);
		if (!probe) {
			const char* d = getenv("DISPLAY");
			Skip("no X server reachable to fall back to (DISPLAY=%s)", d ? d : "<unset>");
		}
		XCloseDisplay(probe);
	}
	Window_SetLogCallback(LogCallback);
	if (!GetSystemWindow().Create(BaseConfig(), &g_events))
		Fail("Create returned false: the window did not fall back to X11");
	Check(LinuxWindow_ActiveBackend() == LinuxBackend::X11, "the active backend is X11");
	g_chk = XOpenDisplay(nullptr);
	g_win = static_cast<Window>(LinuxWindow_X11Window());
	Check(g_win != 0 && GetSystemWindow().NativeHandle() == reinterpret_cast<void*>(g_win), "an X11 window exists");
#ifdef SHARED_WINDOW_HAVE_WAYLAND
	Check(CountLogLines("falling back to X11") == 1, "the log says \"falling back to X11\" once (got %d)", CountLogLines("falling back to X11"));
	Check(CountLogLines("WAYLAND_DISPLAY=does-not-exist") >= 1, "and names the WAYLAND_DISPLAY it tried");
#else
	Check(CountLogLines("no Wayland backend") == 1, "this build has no Wayland: the log says so once");
#endif
	if (kCheckSessionLines) {
#ifdef SHARED_WINDOW_HAVE_WAYLAND
		Check(g_log.size() >= 1 && g_log[0].rfind("Display backend: Wayland", 0) == 0,
		      "the first line names the backend asked for (got \"%s\")", g_log.empty() ? "" : g_log[0].c_str());
#else
		Check(g_log.size() >= 1 && g_log[0].rfind("Display backend: X11", 0) == 0,
		      "the first line names the backend (got \"%s\")", g_log.empty() ? "" : g_log[0].c_str());
#endif
		Check(CountLogLines("XDG_SESSION_TYPE") == 1, "exactly one environment line (got %d)", CountLogLines("XDG_SESSION_TYPE"));
	}
	if (g_chk)
		WaitFor("window to become viewable on the server", [] { return Viewable(); });
	Check(GetSystemWindow().PumpEvents(), "PumpEvents is true");
}

} // namespace

int main(int argc, char** argv)
{
	if (argc < 2) {
		std::fprintf(stderr, "usage: %s <create|resize|fullscreen|close|gl|vulkan|soft-libs|hidden-at-start|hide-show|confine|clip-not-allowed|click-does-not-confine|emergency-restore|image> [-x11|-wayland]\n", argv[0]);
		return 2;
	}
	const std::string scenario = argv[1];
	bool wantWayland = false;
	for (int i = 2; i < argc; ++i) {
		if (std::strcmp(argv[i], "-x11") == 0) LinuxWindow_SetBackendPreference(LinuxBackend::X11);
		else if (std::strcmp(argv[i], "-wayland") == 0) { LinuxWindow_SetBackendPreference(LinuxBackend::Wayland); wantWayland = true; }
	}

	::signal(SIGALRM, OnAlarm);
	alarm(kDeadlineSeconds);

	if (wantWayland) {
#ifndef SHARED_WINDOW_HAVE_WAYLAND
		Skip("this build has no Wayland backend (SHARED_WINDOW_WAYLAND is OFF or its dependencies are missing)");
#else
		if (scenario == "create") ScenarioWlCreate();
		else if (scenario == "resize") ScenarioWlResize();
		else if (scenario == "fullscreen") ScenarioWlFullscreen();
		else if (scenario == "fullscreen-start") ScenarioWlFullscreenStart();
		else if (scenario == "close") ScenarioWlClose();
		else if (scenario == "gl") ScenarioWlGl();
		else if (scenario == "vulkan") ScenarioWlVulkan();
		else if (scenario == "cursor") ScenarioWlCursor();
		else if (scenario == "hints") ScenarioWlHints();
		else {
			std::fprintf(stderr, "no Wayland scenario '%s'\n", scenario.c_str());
			return 2;
		}
		if (g_failures) {
			Say("FAIL", "%d check(s) failed", g_failures);
			Exit(1);
		}
		Say("PASS", "scenario %s (Wayland)", scenario.c_str());
		Exit(0);
#endif
	}

	// No display, no scenario: say which variable is wrong.
	{
		Display* probe = XOpenDisplay(nullptr);
		if (!probe) {
			const char* d = getenv("DISPLAY");
			Skip("no X server reachable (DISPLAY=%s)", d ? d : "<unset>");
		}
		XCloseDisplay(probe);
	}

	if (scenario == "create") ScenarioCreate();
	else if (scenario == "resize") ScenarioResize();
	else if (scenario == "fullscreen") ScenarioFullscreen();
	else if (scenario == "close") ScenarioClose();
	else if (scenario == "gl") ScenarioGl();
	else if (scenario == "vulkan") ScenarioVulkan();
	else if (scenario == "soft-libs") ScenarioSoftLibs();
	else if (scenario == "hidden-at-start") ScenarioHiddenAtStart();
	else if (scenario == "hide-show") ScenarioHideShow();
	else if (scenario == "confine") ScenarioConfine();
	else if (scenario == "clip-not-allowed") ScenarioClipNotAllowed();
	else if (scenario == "click-does-not-confine") ScenarioClickDoesNotConfine();
	else if (scenario == "emergency-child") ScenarioEmergencyChild();   // started by emergency-restore, not by ctest
	else if (scenario == "emergency-restore") ScenarioEmergencyRestore(argv[0]);
	else if (scenario == "image") ScenarioImage();
	else if (scenario == "focus-loss") ScenarioFocusLoss();
	else if (scenario == "monitor-list") ScenarioMonitorList();
	else if (scenario == "hints") ScenarioHints();
	else if (scenario == "placement") ScenarioPlacement();
	else if (scenario == "placement-monitor2") ScenarioPlacementMonitor2();
	else if (scenario == "fullscreen-monitor2") ScenarioFullscreenMonitor2();
	else if (scenario == "bypass-compositor") ScenarioBypassCompositor();
	else if (scenario == "fullscreen-fixed") ScenarioFullscreenFixed();
	else if (scenario == "refresh") ScenarioRefresh();
	else if (scenario == "icon") ScenarioIcon();
	else if (scenario == "keys") ScenarioKeys();
	else if (scenario == "text") ScenarioText();
	else if (scenario == "pointer") ScenarioPointer();
	else if (scenario == "relative") ScenarioRelative();
	else if (scenario == "focus-loss-releases") ScenarioFocusLossReleases();
	else if (scenario == "alt-enter") ScenarioAltEnter();
	else if (scenario == "wayland-fallback") ScenarioWaylandFallback();
	else {
		std::fprintf(stderr, "unknown scenario '%s'\n", scenario.c_str());
		return 2;
	}

	if (g_failures) {
		Say("FAIL", "%d check(s) failed", g_failures);
		Exit(1);
	}
	Say("PASS", "scenario %s", scenario.c_str());
	Exit(0);
}
