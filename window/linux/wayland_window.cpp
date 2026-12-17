// ===========================================================================
// wayland_window.cpp - see wayland_window.h.
//
// Where it came from. The window core (capabilities log, bounds refit, configure
// handling, the fullscreen reconcile with its two-second timeout, focus, the
// confine state machine, the Vulkan surface) is AAE's wayland_window.cpp, with
// AAE's comments kept: they are the lessons. The keyboard, text, modifier,
// synchronized-key, input-reset and pointer button/axis handling is the mp4
// player's windowcode_wayland.cpp (and its forwardWaylandKey rule), moved onto
// the IWindowEvents contract. The default size allowance is AAE's
// linux_main.cpp SizeFromWayland.
//
// Different from AAE on purpose: hide and confine are separate states here
// (hidden = cursorVisible false; confined = clip enabled, allowed and focused),
// a click never turns confinement on (it only re-requests a confine that was
// enabled and lost), and input comes from Wayland itself, not from evdev.
// ===========================================================================
#ifndef SHARED_WINDOW_HAVE_WAYLAND
#error "wayland_window.cpp is only built when CMake finds the Wayland dependencies (SHARED_WINDOW_HAVE_WAYLAND)"
#endif

// native_window FIRST. Its enums have an enumerator called None, and any header
// below that happens to reach <X11/X.h> would #define None to 0L underneath it.
// Nothing in this file uses Xlib, but include order is a cheaper guarantee than
// auditing every header for it.
#include <native_window/egl.h>
#include <native_window/window.h>

#include "wayland_window.h"

#include <dlfcn.h>
#include <linux/input-event-codes.h>   // BTN_LEFT, BTN_SIDE, ...

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <map>
#include <vector>

#include "linux_keys.h"
#include "linux_log.h"
#include "window_keys.h"
#include "window_layout.h"

namespace {

// The window must be at least this big for the compositor to make sense of it
// (native_window's own floor for a content size).
constexpr int kMinLogical = 64;

// What a Wayland client cannot ask: where the panels are, before it has a
// window. The default is a guess from the output size; the compositor's
// configure_bounds, when it sends them, replace it (see Create).
constexpr int kMinHeightAllowance = 112;   // panel plus title bar
constexpr int kMinWidthAllowance = 64;     // a vertical dock

int RoundDiv(int pixels, double scale)
{
	const int v = static_cast<int>(std::lround(pixels / (scale > 0.0 ? scale : 1.0)));
	return v < 1 ? 1 : v;
}

// A key the library reported, as the table the held-key guarantee needs:
// 1 down and reported to the program, 2 down and consumed by the window
// (Alt+Enter), 3 down when the window got the focus (synchronized: held, not a
// fresh press).
struct HeldKey {
	uint32_t wkey = 0;
	unsigned char state = 0;
};

} // namespace

// All native_window state lives here so wayland_window.h stays free of its headers.
struct WaylandWindow::Impl {
	std::unique_ptr<nw::Context>    ctx;
	std::unique_ptr<nw::Window>     win;
	std::unique_ptr<nw::EglBinding> egl;
	nw::WindowId                    winId = 0;

	WindowConfig   config;
	IWindowEvents* events = nullptr;
	WindowState    state;           // PIXELS; State() hands this out
	LinuxGlRequest glRequest;
	bool           haveGlRequest = false;

	bool quit = false;
	int  exitCode = 0;

	// The output the window started on (the hinted one, else the first) and the
	// scale its size was derived with.
	nw::OutputId startOutput = 0;

	// The limits handed to setMinSize / setMaxSize, LOGICAL (0 = none). xdg-shell
	// gives the compositor these as hints for the USER's resizing; a client's own
	// size request is not checked against them, so RequestClientSize does it.
	nw::Size minLogical{ 0, 0 };
	nw::Size maxLogical{ 0, 0 };

	// Last pointer position, LOGICAL, as the compositor reported it. GetMousePos
	// scales it to pixels on the way out.
	double ptrX = 0.0;
	double ptrY = 0.0;
	bool   pointerInside = false;

	// Hide and confine are separate. cursorVisible is the program's wish; the
	// cursor is shown anyway while the window is unfocused. clipEnabled is what
	// EnableCursorClip last set; the confine is wanted only while focused.
	bool cursorVisible = true;
	nw::CursorShape cursorShape = nw::CursorShape::Arrow;   // SetCursorShape

	// The clipboard is read when it changes, not when it is asked for: the text
	// arrives as an event later, and GetClipboardText has to answer at once.
	std::string clipboard;
	bool clipboardHasText = false;
	bool clipEnabled = false;
	bool clipAllowed = true;

	// Cursor visibility as we last TOLD the library: -1 unknown, 0 hidden, 1
	// shown. A cache so that hide/show only costs a Wayland request on a real
	// transition. It is invalidated on focus changes, because the library
	// restores visibility itself when keyboard focus is lost.
	int cursorShown = -1;

	// Whether a Confined capture request is outstanding or active. The library's
	// constraints are ONE-SHOT: once the compositor revokes one (focus loss, the
	// pointer leaving, the user pressing a shell key) it is gone for good and the
	// next request has to be made by us - at the next focus gain, pointer enter
	// or click.
	bool captureRequested = false;
	bool captureUnsupported = false;

	// What we last asked for vs. what the window is doing. state.fullscreen is the
	// REQUESTED state, published at once; the compositor's answer arrives later in
	// a Configure. fullscreenPending holds off reconciling against Configure
	// events that were already in flight when the request went out - those still
	// say "windowed" and would otherwise flip the flag straight back.
	bool fullscreenPending = false;
	std::chrono::steady_clock::time_point fullscreenAsked;

	// Held input: what the program was told is down, so a focus loss can release it.
	std::map<uint32_t, HeldKey> heldKeys;   // by evdev code
	bool     buttonHeld[5] = {};            // by PointerButton
	uint32_t modifiers = 0;                 // nw::Modifier bits
	bool     textSuppressed = false;        // the key of this event group was taken by the program

	// Logging is bounded: these events fire for the life of the session and a
	// line per occurrence would drown the log in the first minute.
	int  focusLogCount = 0;
	int  captureLogCount = 0;
	int  configureLogCount = 0;
	int  unknownKeyLog = 0;
	int  swapLogCount = 0;
	bool deferLogged = false;
	bool setMousePosLogged = false;
	bool iconLogged = false;
	bool clipDeniedLogged = false;

	IWindowEvents& Events()
	{
		static IWindowEvents none;
		return events ? *events : none;
	}
};

WaylandWindow::WaylandWindow() = default;

WaylandWindow::~WaylandWindow()
{
	Destroy();
}

// ===========================================================================
// Connect, Create, Destroy
// ===========================================================================
bool WaylandWindow::Connect(std::string* error)
{
	if (m_impl && m_impl->ctx)
		return true;
	if (!m_impl)
		m_impl.reset(new Impl());

	nw::ContextOptions opts;   // empty displayName: the library reads WAYLAND_DISPLAY
	nw::Error err;
	m_impl->ctx = nw::Context::create(opts, err,
		[](const nw::Error& e) {
			// Terminal connection errors are reported through here after the
			// dispatch that caused them has unwound.
			WLOG_WARN("native_window: %s", e.message.c_str());
		});

	if (!m_impl->ctx) {
		// Naming WAYLAND_DISPLAY matters for the same reason naming DISPLAY does
		// in the X11 backend: a missing or wrong socket is by far the most common
		// cause, and "cannot connect" alone sends people looking at the GPU.
		const char* disp = getenv("WAYLAND_DISPLAY");
		std::string reason = err.message.empty() ? std::string("unknown error") : err.message;
		reason += " (WAYLAND_DISPLAY=";
		reason += (disp && *disp) ? disp : "<unset>";
		reason += ")";
		if (error)
			*error = reason;
		return false;   // the Impl stays: it may already hold the GL request
	}

	const char* disp = getenv("WAYLAND_DISPLAY");
	WLOG_INFO("WaylandWindow: connected to the compositor (WAYLAND_DISPLAY=%s)", (disp && *disp) ? disp : "<unset>");
	return true;
}

bool WaylandWindow::Create(const WindowConfig& config, IWindowEvents* events)
{
	if (m_impl && m_impl->win)
		return false;

	std::string why;
	if (!Connect(&why)) {
		WLOG_ERROR("WaylandWindow: cannot connect: %s", why.c_str());
		return false;
	}
	Impl& s = *m_impl;
	s.config = config;
	s.events = events;
	s.state = WindowState{};
	s.quit = false;
	s.exitCode = 0;
	s.focusLogCount = s.captureLogCount = s.configureLogCount = s.unknownKeyLog = s.swapLogCount = 0;

	// What the compositor offers decides what cursor capture can do, so it goes
	// in the log up front. Four builds of the X11 backend were spent assuming
	// the environment; this makes it a fact on the first line instead.
	const nw::Capabilities caps = s.ctx->capabilities();
	WLOG_INFO("WaylandWindow: capabilities: serverDecorations=%d cursorShape=%d "
	          "pointerConstraints=%d relativePointer=%d fractionalScale=%d idleInhibit=%d",
	          caps.serverDecorations ? 1 : 0, caps.cursorShape ? 1 : 0,
	          caps.pointerConstraints ? 1 : 0, caps.relativePointer ? 1 : 0,
	          caps.fractionalScale ? 1 : 0, caps.idleInhibit ? 1 : 0);
	if (!caps.pointerConstraints)
		WLOG_WARN("WaylandWindow: compositor has no pointer-constraints protocol - "
		          "the cursor will be hidden but cannot be confined to the window");

	const std::vector<nw::Output> outs = s.ctx->outputs();
	if (outs.empty())
		WLOG_INFO("WaylandWindow: compositor reported no outputs");
	for (const nw::Output& o : outs)
		WLOG_INFO("WaylandWindow: output %s%s%s: %dx%d px, scale %d, %.2f Hz",
		          o.name.empty() ? "(unnamed)" : "'", o.name.c_str(),
		          o.name.empty() ? "" : "'", o.pixels.width, o.pixels.height, o.scale,
		          o.refreshMilliHz / 1000.0);

	// The output the size is derived from: the one startingMonitorId names (an
	// output name), else the first with a usable mode. Wayland places the window
	// itself, so this decides the scale and the fullscreen hint, not a position.
	const nw::Output* chosen = nullptr;
	if (!config.startingMonitorId.empty())
		for (const nw::Output& o : outs)
			if (o.name == config.startingMonitorId) { chosen = &o; break; }
	if (!chosen && !config.startingMonitorId.empty())
		WLOG_INFO("WaylandWindow: no output named '%s'; using the first", config.startingMonitorId.c_str());
	if (!chosen)
		for (const nw::Output& o : outs)
			if (o.pixels.width > 0 && o.pixels.height > 0) { chosen = &o; break; }
	const double outScale = (chosen && chosen->scale > 0) ? chosen->scale : 1.0;
	s.startOutput = chosen ? chosen->id : 0;

	// Requested size: pixels / scale, rounded, as LOGICAL units.
	const int wantW = config.clientWidth > 0 ? config.clientWidth : 1024;
	const int wantH = config.clientHeight > 0 ? config.clientHeight : 768;
	int logW = RoundDiv(wantW, outScale);
	int logH = RoundDiv(wantH, outScale);

	float aspect = config.aspectRatio;
	if (aspect <= 0.0f)
		aspect = static_cast<float>(wantW) / static_cast<float>(wantH);

	if (config.fitAspectToWorkArea && chosen && chosen->pixels.width > 0 && chosen->pixels.height > 0) {
		// The default size is a GUESS (output size minus a margin) because a Wayland
		// client cannot ask where the panels are before it has a window. It has to
		// cover a panel PLUS the title bar: 64 did not (GNOME's 32 px top bar + a
		// ~34 px client title bar, Plasma's 44-52 px panel + ~30 px server title bar),
		// which put the bottom of the window under the taskbar. Scaled with the
		// output so a tall display with a scaled-up panel is covered too, and a side
		// margin for a vertical dock (Ubuntu). (The integer scale is also all the
		// output reports, so a fractionally scaled desktop yields a conservative
		// default - it is only a default, and the window is resizable.)
		const int outW = RoundDiv(chosen->pixels.width, outScale);
		const int outH = RoundDiv(chosen->pixels.height, outScale);
		const int heightAllowance = std::max(kMinHeightAllowance, outH / 10);
		const int widthAllowance = std::max(kMinWidthAllowance, outW / 20);
		SysRect usable;
		usable.right = outW - widthAllowance;
		usable.bottom = outH - heightAllowance;
		if (usable.width() >= kMinLogical && usable.height() >= kMinLogical) {
			int fw = 0, fh = 0;
			winlayout::AspectFitWindowRect(aspect, winlayout::FrameSize{}, usable, &fw, &fh);
			if (fw >= kMinLogical && fh >= kMinLogical) { logW = fw; logH = fh; }
		}
	}

	nw::WindowOptions opts;
	opts.size.width = logW;
	opts.size.height = logH;
	opts.title = config.title;
	opts.appId = config.nativeClassName;   // must match the installed .desktop file name: the compositor uses it for the icon and the taskbar group
	opts.decorated = true;
	WLOG_INFO("WaylandWindow: requesting %dx%d logical (%dx%d px at output scale %.2f), app id %s",
	          opts.size.width, opts.size.height, wantW, wantH, outScale, opts.appId.c_str());

	nw::Error err;
	s.win = s.ctx->createWindow(opts, err);
	if (!s.win) {
		WLOG_ERROR("WaylandWindow: createWindow failed: %s", err.message.empty() ? "unknown error" : err.message.c_str());
		Destroy();
		return false;
	}
	s.winId = s.win->id();

	// Work-area fit. The initial configure may have carried
	// xdg_toplevel.configure_bounds, which IS the usable area for this window,
	// panels and decorations already excluded. The library has already shrunk
	// anything larger than it; for fitAspectToWorkArea also grow/shrink to the
	// largest window at the aspect that fits it - what the Windows backend does with
	// the work area. An oversize request keeps its own aspect and is refit to fit.
	nw::Size target{ logW, logH };
	bool refit = false;
	{
		const nw::WindowState pre = s.win->state();
		const nw::Size b = pre.bounds;
		if (b.width > 0 && b.height > 0) {
			WLOG_INFO("WaylandWindow: compositor bounds %dx%d logical (usable area)", b.width, b.height);
			if (!pre.fullscreen && !pre.maximized) {
				float fitAspect = aspect;
				bool want = false;
				if (config.fitAspectToWorkArea) {
					want = true;
				} else if (logW > b.width || logH > b.height) {
					fitAspect = static_cast<float>(logW) / static_cast<float>(logH);
					want = true;
				}
				if (want) {
					SysRect area;
					area.right = b.width;
					area.bottom = b.height;
					int fw = 0, fh = 0;
					winlayout::AspectFitWindowRect(fitAspect, winlayout::FrameSize{}, area, &fw, &fh);
					if (fw >= kMinLogical && fh >= kMinLogical &&
					    (fw != pre.logicalSize.width || fh != pre.logicalSize.height)) {
						target = nw::Size{ fw, fh };
						const nw::RequestResult r = s.win->requestSize(target);
						refit = true;
						WLOG_INFO("WaylandWindow: window refit to bounds: %dx%d -> %dx%d logical (result=%d)",
						          pre.logicalSize.width, pre.logicalSize.height, fw, fh, static_cast<int>(r));
					}
				}
			}
			if (!refit && (pre.logicalSize.width != logW || pre.logicalSize.height != logH))
				WLOG_WARN("WaylandWindow: requested %dx%d does not fit the usable area - clamped to %dx%d logical",
				          logW, logH, pre.logicalSize.width, pre.logicalSize.height);
		} else {
			WLOG_INFO("WaylandWindow: compositor sent no configure_bounds - keeping the margin-based default");
		}
	}

	// Size limits, in LOGICAL content units. A maximum below the default 64x64
	// minimum is Invalid until setMinSize has been called, so the minimum goes
	// first. resizable=false is minimum == maximum == the size the window has.
	{
		const nw::WindowState cur = s.win->state();
		const nw::Size now = refit ? target : cur.logicalSize;
		const double scale = cur.scale > 0.0 ? cur.scale : outScale;
		nw::Size minSize{ RoundDiv(config.minClientWidth > 0 ? config.minClientWidth : 1, scale),
		                  RoundDiv(config.minClientHeight > 0 ? config.minClientHeight : 1, scale) };
		if (!config.resizable)
			minSize = now;
		s.minLogical = nw::Size{ 0, 0 };
		s.maxLogical = nw::Size{ 0, 0 };
		nw::RequestResult r = s.win->setMinSize(minSize);
		if (r != nw::RequestResult::Accepted)
			WLOG_WARN("WaylandWindow: minimum size %dx%d logical not accepted (result=%d)", minSize.width, minSize.height, static_cast<int>(r));
		else
			s.minLogical = minSize;
		if (!config.resizable) {
			r = s.win->setMaxSize(now);
			if (r != nw::RequestResult::Accepted) {
				WLOG_WARN("WaylandWindow: maximum size %dx%d logical not accepted (result=%d)", now.width, now.height, static_cast<int>(r));
			} else {
				s.maxLogical = now;
				WLOG_INFO("WaylandWindow: fixed size %dx%d logical (minimum == maximum)", now.width, now.height);
			}
		} else {
			WLOG_INFO("WaylandWindow: minimum size %dx%d logical", minSize.width, minSize.height);
		}
	}

	// createWindow does not return until the first configure has been
	// acknowledged, so the state is already real. The program reads PIXELS: the
	// Vulkan extent and glViewport are in framebuffer pixels, which differ from the
	// logical size whenever the scale is not 1.
	const nw::WindowState st = s.win->state();
	s.state.clientWidth = st.framebufferSize.width;
	s.state.clientHeight = st.framebufferSize.height;
	s.state.dpiScale = static_cast<float>(st.scale);
	s.state.fullscreen = st.fullscreen;
	s.state.minimized = false;
	// Starts true, as the X11 backend reads the real focus: a Wayland compositor
	// is free to withhold keyboard focus until the user clicks, and starting false
	// would leave the pointer visible and unconfined from the first frame.
	s.state.focused = true;
	s.state.windowedRect = SysRect{ 0, 0, s.state.clientWidth, s.state.clientHeight };

	s.cursorVisible = config.cursorVisible;
	s.cursorShape = nw::CursorShape::Arrow;
	s.clipAllowed = config.cursorClipAllowed;
	s.clipEnabled = config.cursorClip && config.cursorClipAllowed;
	s.cursorShown = -1;
	s.captureRequested = false;
	s.captureUnsupported = false;
	s.heldKeys.clear();
	for (bool& b : s.buttonHeld) b = false;
	s.modifiers = 0;
	s.textSuppressed = false;

	// Hide the pointer now, before any frame exists. A Wayland client can only
	// change the pointer image in response to a wl_pointer.enter, and the library
	// applies THIS flag at that very instant - which is what the X11 backend's
	// whole stack of workarounds (blank window cursor, XFixes, root cursor, XTEST
	// nudges, priming frames) existed to approximate. The enter cannot be
	// delivered before the first PumpEvents, so setting the flag here is early
	// enough.
	ApplyCursorVisibility();
	UpdateConfinement();
	UpdateKeepAwake();

	{
		const nw::RequestResult rr = s.win->setRelativeMotion(true);
		if (rr == nw::RequestResult::Accepted)
			WLOG_INFO("WaylandWindow: raw motion: relative pointer requested (OnPointerRelative while focused and the pointer is over the window)");
		else
			WLOG_INFO("WaylandWindow: raw motion: relative-pointer protocol not available (result=%d) - OnPointerRelative will not be sent", static_cast<int>(rr));
	}

	WLOG_INFO("WaylandWindow: created: logical %dx%d, framebuffer %dx%d, scale %.3f",
	          st.logicalSize.width, st.logicalSize.height, st.framebufferSize.width, st.framebufferSize.height, st.scale);

	if (config.fullscreen)
		RequestFullscreen(true, s.startOutput);   // the starting monitor is the fullscreen output hint

	return true;
}

void WaylandWindow::Destroy()
{
	if (!m_impl)
		return;
	Impl& s = *m_impl;

	// The binding holds a pointer to the window and must go first; the Vulkan
	// surface is the program's and is normally gone by now. Then window before
	// context. Dropping the window also releases any pointer capture, the cursor
	// and the idle inhibit; there is no root cursor or XFixes state to hand back,
	// which is the other half of why this path is so much shorter than X11's.
	s.egl.reset();
	s.win.reset();
	s.ctx.reset();
	m_impl.reset();
}

// ===========================================================================
// Events
// ===========================================================================
bool WaylandWindow::PumpEvents()
{
	if (!m_impl || !m_impl->ctx || !m_impl->win)
		return false;
	Impl& s = *m_impl;

	// Non-blocking: the frame loop is paced by the program. false means the
	// connection is gone for good; the ConnectionError event below carries the reason.
	if (!s.ctx->pump(std::chrono::milliseconds(0)))
		s.quit = true;

	for (const nw::Event& e : s.ctx->takeEvents()) {
		// Events for other windows cannot happen with one window; ConnectionError
		// and queue overflow carry window 0, which must still get through.
		if (e.window && e.window != s.winId)
			continue;
		HandleEvent(e);
		if (!m_impl || !m_impl->win)
			return false;   // a callback destroyed the window
	}

	// A fullscreen request the compositor never answered (refused outright, or
	// the answer matched the old state) would leave the published flag wrong
	// forever, because Configure events are what reconcile it. After a couple of
	// seconds stop waiting and believe the window.
	if (s.fullscreenPending &&
	    std::chrono::steady_clock::now() - s.fullscreenAsked > std::chrono::seconds(2)) {
		s.fullscreenPending = false;
		const bool actual = s.win->state().fullscreen;
		if (actual != s.state.fullscreen) {
			WLOG_WARN("WaylandWindow: fullscreen %s was not honored by the compositor", s.state.fullscreen ? "on" : "off");
			s.state.fullscreen = actual;
		}
	}

	return !s.quit;
}

void WaylandWindow::HandleEvent(const nw::Event& e)
{
	Impl& s = *m_impl;
	switch (e.type) {
	case nw::EventType::Configure:
		HandleConfigure(e);
		break;

	case nw::EventType::Close:
		WLOG_INFO("WaylandWindow: close requested");
		// The program may refuse (it is showing its own confirmation).
		if (s.Events().OnCloseRequested()) {
			WLOG_INFO("WaylandWindow: close allowed - quitting");
			RequestQuit(0);
		}
		break;

	case nw::EventType::ConnectionError:
		WLOG_ERROR("WaylandWindow: connection lost: %s", e.error.message.empty() ? "unknown error" : e.error.message.c_str());
		s.quit = true;
		break;

	case nw::EventType::KeyboardFocus:
	{
		if (s.focusLogCount < 8) {
			++s.focusLogCount;
			WLOG_INFO("WaylandWindow: keyboard focus %s (clipEnabled=%d)", e.focused ? "gained" : "lost", s.clipEnabled ? 1 : 0);
		}
		// The library restores cursor visibility itself when keyboard focus is
		// lost (a held-input reset), so the cached state can no longer be trusted:
		// forget it and re-assert. A hidden cursor is shown while unfocused and the
		// confine is dropped, so the desktop never loses its pointer over our
		// window; focus gained re-requests both.
		const bool changed = (e.focused != s.state.focused);
		s.state.focused = e.focused;
		if (!e.focused) {
			// Before OnFocusChanged(false): the program sees every key and button it
			// was told is down released first, so nothing sticks.
			ReleaseHeldInput();
			s.modifiers = 0;
		}
		s.cursorShown = -1;
		ReassertCursor();
		UpdateKeepAwake();
		if (changed)
			s.Events().OnFocusChanged(e.focused);
		break;
	}

	case nw::EventType::PointerFocus:
	{
		const bool changed = (e.focused != s.pointerInside);
		s.pointerInside = e.focused;
		if (e.focused) {
			s.ptrX = e.x;
			s.ptrY = e.y;
		}
		if (changed)
			s.Events().OnPointerHover(e.focused);
		// A confine can only be requested for a pointer that is INSIDE the surface;
		// a request made earlier (at startup, or after a revoke caused by the
		// pointer leaving) was deferred until now.
		if (e.focused)
			UpdateConfinement();
		break;
	}

	case nw::EventType::PointerMotion:
	{
		s.ptrX = e.x;
		s.ptrY = e.y;
		int px = 0, py = 0;
		GetMousePos(&px, &py);
		s.Events().OnPointerMove(px, py);
		break;
	}

	case nw::EventType::PointerButton:
	{
		PointerButton button;
		switch (e.code) {
		case BTN_LEFT:   button = PointerButton::Left;   break;
		case BTN_RIGHT:  button = PointerButton::Right;  break;
		case BTN_MIDDLE: button = PointerButton::Middle; break;
		case BTN_SIDE:   button = PointerButton::X1;     break;
		case BTN_EXTRA:  button = PointerButton::X2;     break;
		default: return;
		}
		const int index = static_cast<int>(button);
		if (e.pressed) {
			s.buttonHeld[index] = true;
		} else {
			// A release the reset already reported is not reported twice.
			if (!s.buttonHeld[index])
				break;
			s.buttonHeld[index] = false;
		}
		int px = 0, py = 0;
		GetMousePos(&px, &py);
		s.Events().OnPointerButton(button, e.pressed, px, py);
		// A click NEVER turns confinement on (Win32's rule). Only a confine that
		// was enabled and has been lost is asked for again.
		if (e.pressed)
			UpdateConfinement();
		break;
	}

	case nw::EventType::PointerAxis:
	{
		// The mp4 player's rule: wheel steps when the compositor gives them
		// (value120 fractions included), else the continuous axis at ten units per
		// notch. Wayland's vertical axis is positive downward, the contract's dy is
		// positive away from the user; the horizontal axis is positive right on both.
		const double dy = e.wheelY != 0.0 ? -e.wheelY : -e.dy / 10.0;
		const double dx = e.wheelX != 0.0 ? e.wheelX : e.dx / 10.0;
		if (dx != 0.0 || dy != 0.0)
			s.Events().OnPointerWheel(dx, dy);
		break;
	}

	case nw::EventType::RelativeMotion:
		// Delivered only while the window has the focus. The library sends it while
		// the pointer is over the window, with or without a capture (see
		// setRelativeMotion in Create).
		if (s.state.focused && (e.dx != 0.0 || e.dy != 0.0))
			s.Events().OnPointerRelative(e.dx, e.dy);
		break;

	case nw::EventType::CaptureChanged:
	{
		if (s.captureLogCount < 8) {
			++s.captureLogCount;
			const char* what = "inactive";
			switch (e.capture) {
			case nw::CaptureState::Pending: what = "pending (requested, not yet granted)"; break;
			case nw::CaptureState::Active:  what = "active (pointer confined)"; break;
			case nw::CaptureState::Revoked: what = "revoked by the compositor"; break;
			default: break;
			}
			WLOG_INFO("WaylandWindow: pointer capture %s", what);
		}
		// Only a REVOKE is involuntary. Everything else follows a request we made
		// ourselves and has already updated captureRequested.
		if (e.capture == nw::CaptureState::Revoked)
			s.captureRequested = false;
		s.state.cursorClipped = (e.capture == nw::CaptureState::Active);
		break;
	}

	case nw::EventType::Modifiers:
		s.modifiers = e.modifiers;
		break;

	case nw::EventType::Key:
		HandleKey(e);
		break;

	case nw::EventType::Text:
	{
		// After the key down, and not when the program took the key or Control or
		// Alt is held (a shortcut is not typing). Control characters are dropped by
		// the conversion.
		if (s.textSuppressed || (s.modifiers & (nw::Control | nw::Alt)))
			break;
		uint32_t units[64];
		const int n = Utf8ToUtf16Units(e.text.c_str(), units, 64);
		for (int i = 0; i < n; ++i)
			s.Events().OnTextInput(units[i]);
		break;
	}

	case nw::EventType::InputReset:
		// The library has just released everything it thought was held (the Key and
		// PointerButton releases came first), restored cursor visibility and dropped
		// any capture. On a queue overflow it clears the queue, emits the capture
		// revoke and THEN this reset, so by the time it arrives captureRequested is
		// already false and nothing else would re-confine the pointer until the next
		// focus change or click: forget the cached state and re-assert now.
		ReleaseHeldInput();
		s.modifiers = 0;
		s.textSuppressed = false;
		s.cursorShown = -1;
		ReassertCursor();
		break;

	case nw::EventType::ClipboardChanged:
		s.win->requestClipboardText(e.seat);
		break;

	case nw::EventType::Clipboard:
		s.clipboardHasText = !e.error;
		s.clipboard = s.clipboardHasText ? e.text : std::string();
		break;

	case nw::EventType::Drop:
		if (e.error)
			WLOG_WARN("WaylandWindow: a drop was not taken: %s", e.error.message.c_str());
		else if (!e.paths.empty()) {
			int x = 0, y = 0;
			GetMousePos(&x, &y);
			s.Events().OnFilesDropped(e.paths, x, y);
		}
		break;

	// Deliberately ignored: Activation, OutputsChanged, Preedit,
	// DeleteSurroundingText: features the contract has no call for.
	default:
		break;
	}
}

void WaylandWindow::HandleConfigure(const nw::Event& e)
{
	Impl& s = *m_impl;
	const int newW = e.state.framebufferSize.width;
	const int newH = e.state.framebufferSize.height;
	// Configure also fires for scale and output changes that leave the pixel size
	// alone, so only react to an actual size change.
	const bool sizeChanged = (newW != s.state.clientWidth) || (newH != s.state.clientHeight);
	const float newScale = static_cast<float>(e.state.scale);
	const bool scaleChanged = std::fabs(newScale - s.state.dpiScale) > 1e-4f;

	s.state.clientWidth = newW;
	s.state.clientHeight = newH;
	s.state.dpiScale = newScale;
	if (!e.state.fullscreen && !e.state.maximized && newW > 0 && newH > 0)
		s.state.windowedRect = SysRect{ 0, 0, newW, newH };

	if (s.configureLogCount == 0 || (sizeChanged && s.configureLogCount < 8)) {
		++s.configureLogCount;
		WLOG_INFO("WaylandWindow: configure: logical %dx%d, framebuffer %dx%d, scale %.3f, fullscreen=%d",
		          e.state.logicalSize.width, e.state.logicalSize.height, newW, newH, e.state.scale, e.state.fullscreen ? 1 : 0);
	}

	// Reconcile fullscreen with what the compositor says. The user can also toggle
	// it from the compositor (window menu, a shell shortcut) without us asking, and
	// a request can be refused.
	if (s.fullscreenPending) {
		if (e.state.fullscreen == s.state.fullscreen)
			s.fullscreenPending = false;
	} else if (e.state.fullscreen != s.state.fullscreen) {
		WLOG_INFO("WaylandWindow: compositor changed fullscreen to %s", e.state.fullscreen ? "on" : "off");
		s.state.fullscreen = e.state.fullscreen;
	}

	if (scaleChanged)
		s.Events().OnDpiChanged(newScale);

	// THE resize hook. On X11 a ConfigureNotify is followed by whatever the
	// renderer needs; on Wayland a resize need NOT make a Vulkan swapchain report
	// OUT_OF_DATE, so without this call the swapchain keeps its old extent. The
	// program rebuilds it from OnResize.
	if (sizeChanged && newW > 0 && newH > 0)
		s.Events().OnResize(newW, newH);
}

// ===========================================================================
// Keyboard
// ===========================================================================
// What the program was told is down is told up, keys then buttons, so nothing
// stays stuck. The caller then sends OnFocusChanged(false) when it is a focus loss.
void WaylandWindow::ReleaseHeldInput()
{
	Impl& s = *m_impl;
	// A key still in the table because the window had it when it got the focus
	// (state 3) was never reported down; its release is still reported ("not held"
	// is all it means), as the X11 backend does for a key down before the focus.
	std::map<uint32_t, HeldKey> held;
	held.swap(s.heldKeys);
	for (const auto& kv : held)
		if (kv.second.state != 2)
			s.Events().OnKeyUp(kv.second.wkey);

	int px = 0, py = 0;
	bool havePos = false;
	for (int b = 0; b < 5; ++b) {
		if (!s.buttonHeld[b])
			continue;
		s.buttonHeld[b] = false;
		if (!havePos) {
			GetMousePos(&px, &py);
			havePos = true;
		}
		s.Events().OnPointerButton(static_cast<PointerButton>(b), false, px, py);
	}
}

void WaylandWindow::HandleKey(const nw::Event& e)
{
	Impl& s = *m_impl;

	// Group 0 of the layout the compositor resolved, plus the evdev code as the
	// fallback for keysyms the table lacks (a non-Latin layout, shifted
	// punctuation): shortcuts keep a stable identity there. UTF-8 text arrives
	// separately.
	const uint32_t wkey = LinuxKeyToWKey(e.symbol, e.code);

	// Each key event starts a new group; the Text events that follow it belong to it.
	s.textSuppressed = false;

	auto it = s.heldKeys.find(e.code);
	if (!e.pressed) {
		// A release for a key the table does not hold was already released by a
		// reset (the library sends the releases and then InputReset) or never
		// reported; nothing to say.
		if (it == s.heldKeys.end())
			return;
		const HeldKey held = it->second;
		s.heldKeys.erase(it);
		if (held.state != 2)   // 2: the window consumed the press (Alt+Enter), nothing to release
			s.Events().OnKeyUp(held.wkey);
		return;
	}

	// Focus-enter held keys restore modifiers through separate modifier events;
	// reporting fresh downs would trigger application shortcuts on alt-tab. They
	// only enter the held table.
	if (e.synchronized) {
		if (wkey)
			s.heldKeys[e.code] = HeldKey{ wkey, 3 };
		return;
	}

	// The library's own repeats arrive with `repeat` set: forwarded as
	// OnKeyDown(key, true) for a key the program was told is down. The repeat of a
	// key the window consumed produces no text either.
	if (e.repeat) {
		if (it == s.heldKeys.end())
			return;
		if (it->second.state == 1)
			s.textSuppressed = s.Events().OnKeyDown(it->second.wkey, true);
		else if (it->second.state == 2)
			s.textSuppressed = true;
		return;
	}

	// Alt+Enter is the window's: it toggles fullscreen and the program sees
	// neither the key nor any text.
	if (wkey == WKEY_RETURN && ((s.modifiers | e.modifiers) & nw::Alt) && s.config.altEnterTogglesFullscreen) {
		s.heldKeys[e.code] = HeldKey{ wkey, 2 };
		s.textSuppressed = true;
		ToggleBorderlessFullscreen();
		return;
	}

	if (wkey) {
		s.heldKeys[e.code] = HeldKey{ wkey, 1 };
		// Text is suppressed for the event group whose OnKeyDown returned true.
		s.textSuppressed = s.Events().OnKeyDown(wkey, false);
	} else if (s.unknownKeyLog < 4) {
		++s.unknownKeyLog;
		WLOG_INFO("WaylandWindow: key with no WKEY (evdev code %u, keysym 0x%x): not reported as a key", e.code, e.symbol);
	}
}

// ===========================================================================
// State and sizes
// ===========================================================================
const WindowState& WaylandWindow::State() const
{
	static const WindowState none;
	return m_impl ? m_impl->state : none;
}

int   WaylandWindow::ClientWidth()  const { return m_impl ? m_impl->state.clientWidth : 0; }
int   WaylandWindow::ClientHeight() const { return m_impl ? m_impl->state.clientHeight : 0; }
float WaylandWindow::DpiScale()     const { return m_impl ? m_impl->state.dpiScale : 1.0f; }

bool WaylandWindow::RequestClientSize(int w, int h)
{
	if (!m_impl || !m_impl->win || w <= 0 || h <= 0)
		return false;
	Impl& s = *m_impl;
	const double scale = s.win->state().scale;
	nw::Size want{ RoundDiv(w, scale), RoundDiv(h, scale) };
	// Inside the limits the window was created with (see Impl::minLogical).
	if (s.minLogical.width > 0)  want.width  = std::max(want.width,  s.minLogical.width);
	if (s.minLogical.height > 0) want.height = std::max(want.height, s.minLogical.height);
	if (s.maxLogical.width > 0)  want.width  = std::min(want.width,  s.maxLogical.width);
	if (s.maxLogical.height > 0) want.height = std::min(want.height, s.maxLogical.height);
	const nw::RequestResult r = s.win->requestSize(want);
	if (r != nw::RequestResult::Accepted)
		WLOG_WARN("WaylandWindow: size request %dx%d px not accepted (result=%d)", w, h, static_cast<int>(r));
	return r == nw::RequestResult::Accepted;
}

// ===========================================================================
// Fullscreen
// ===========================================================================
void WaylandWindow::RequestFullscreen(bool on, unsigned outputHint)
{
	Impl& s = *m_impl;
	const nw::RequestResult r = s.win->requestFullscreen(on, outputHint);
	if (r != nw::RequestResult::Accepted) {
		WLOG_WARN("WaylandWindow: fullscreen %s request not accepted (result=%d)", on ? "on" : "off", static_cast<int>(r));
		return;
	}

	// Publish on REQUEST, as the Win32 and X11 versions do. The compositor's
	// answer reconciles it in PumpEvents.
	s.state.fullscreen = on;
	s.fullscreenPending = true;
	s.fullscreenAsked = std::chrono::steady_clock::now();
	WLOG_INFO("WaylandWindow: fullscreen %s", on ? "on" : "off");
}

void WaylandWindow::SetFullscreen(bool fullscreen)
{
	if (!m_impl || !m_impl->win || fullscreen == m_impl->state.fullscreen)
		return;
	RequestFullscreen(fullscreen, 0);   // 0: the output the window is on
}

void WaylandWindow::ToggleBorderlessFullscreen()
{
	if (!m_impl || !m_impl->win)
		return;
	SetFullscreen(!m_impl->state.fullscreen);
}

void WaylandWindow::SetTitle(const char* utf8)
{
	if (m_impl && m_impl->win)
		m_impl->win->setTitle(utf8 ? utf8 : "");
}

// ===========================================================================
// Cursor
// ===========================================================================
// Visibility is set on the window and the library applies it at pointer enter,
// so it is correct even when called before any enter has happened - which is the
// whole difference from the X11 path. Hidden means cursorVisible == false and
// nothing else; a hidden cursor is shown while the window is unfocused.
void WaylandWindow::ApplyCursorVisibility()
{
	Impl& s = *m_impl;
	if (!s.win)
		return;
	const bool shown = s.cursorVisible || !s.state.focused;
	const int v = shown ? 1 : 0;
	if (v == s.cursorShown)
		return;
	s.cursorShown = v;
	s.win->setCursor(s.cursorShape, shown);
}

// Confined means clip enabled, allowed and focused, and nothing else. Requests
// only on TRANSITIONS: the library's constraints are one-shot, so a per-frame
// re-request (the X11 grab-retry pattern) would churn Wayland objects for
// nothing; the events that matter - focus, pointer enter, a click - each call
// back into here.
void WaylandWindow::UpdateConfinement()
{
	Impl& s = *m_impl;
	if (!s.win)
		return;
	const bool want = s.clipEnabled && s.clipAllowed && s.state.focused;

	if (want && !s.captureRequested && !s.captureUnsupported) {
		const nw::RequestResult r = s.win->requestPointerCapture(nw::CaptureMode::Confined);
		if (r == nw::RequestResult::Accepted) {
			s.captureRequested = true;
			s.deferLogged = false;
			if (s.captureLogCount < 8)
				WLOG_INFO("WaylandWindow: confine requested (the compositor grants it asynchronously)");
		} else if (r == nw::RequestResult::Unsupported) {
			s.captureUnsupported = true;
			WLOG_WARN("WaylandWindow: confine request unsupported - the cursor is not confined");
		} else if (!s.deferLogged) {
			// Invalid/Failed: the pointer is not over the window (yet), so there is
			// nothing to confine. Logged once per deferral; PointerFocus retries.
			s.deferLogged = true;
			WLOG_INFO("WaylandWindow: confine deferred (result=%d) - pointer is not over the window; retrying when it enters",
			          static_cast<int>(r));
		}
	} else if (!want && s.captureRequested) {
		s.win->requestPointerCapture(nw::CaptureMode::None);
		s.captureRequested = false;
		s.state.cursorClipped = false;
	}
	if (!s.captureRequested)
		s.state.cursorClipped = false;
}

void WaylandWindow::ReassertCursor()
{
	ApplyCursorVisibility();
	UpdateConfinement();
}

void WaylandWindow::SetCursorVisible(bool visible)
{
	if (!m_impl || !m_impl->win)
		return;
	m_impl->cursorVisible = visible;
	ApplyCursorVisibility();
}

void WaylandWindow::EnableCursorClip(bool enable)
{
	if (!m_impl || !m_impl->win)
		return;
	Impl& s = *m_impl;
	if (enable && !s.clipAllowed) {
		// cursorClipAllowed=false is final, as on Windows.
		if (!s.clipDeniedLogged) {
			s.clipDeniedLogged = true;
			WLOG_INFO("WaylandWindow: EnableCursorClip(true) ignored: cursorClipAllowed is false");
		}
		return;
	}
	s.clipEnabled = enable;
	UpdateConfinement();
}

void WaylandWindow::ForceCursorClipUpdate()
{
	if (!m_impl || !m_impl->win)
		return;
	// Visibility first, and independently of the confine, as in the X11 backend:
	// it must not inherit the confine's failure modes.
	m_impl->cursorShown = -1;
	ReassertCursor();
}

void WaylandWindow::SetMousePos(int x, int y)
{
	(void)x; (void)y;
	// Wayland gives clients no way to move the pointer, and the library makes no
	// claim to. Logged once so a caller finds out why it does nothing.
	if (m_impl && !m_impl->setMousePosLogged) {
		m_impl->setMousePosLogged = true;
		WLOG_INFO("WaylandWindow: SetMousePos is not supported on Wayland - ignored");
	}
}

void WaylandWindow::GetMousePos(int* x, int* y) const
{
	if (x) *x = 0;
	if (y) *y = 0;
	if (!m_impl || !m_impl->win)
		return;
	// The compositor reports LOGICAL coordinates; every other backend returns
	// window-relative PIXELS, which is what callers compare against clientWidth.
	const double scale = m_impl->state.dpiScale;
	if (x) *x = static_cast<int>(std::lround(m_impl->ptrX * scale));
	if (y) *y = static_cast<int>(std::lround(m_impl->ptrY * scale));
}

// Goes through ApplyCursorVisibility, so the shape never shows a hidden cursor.
// A custom image wins inside the library.
void WaylandWindow::SetCursorShape(PointerShape shape)
{
	if (!m_impl || !m_impl->win)
		return;
	nw::CursorShape wanted = nw::CursorShape::Arrow;
	switch (shape) {
	case PointerShape::Arrow:      break;
	case PointerShape::TextBeam:   wanted = nw::CursorShape::Text; break;
	case PointerShape::ResizeH:    wanted = nw::CursorShape::ResizeHorizontal; break;
	case PointerShape::ResizeV:    wanted = nw::CursorShape::ResizeVertical; break;
	case PointerShape::Move:       wanted = nw::CursorShape::Move; break;
	case PointerShape::ResizeNWSE: wanted = nw::CursorShape::ResizeNWSE; break;
	case PointerShape::ResizeNESW: wanted = nw::CursorShape::ResizeNESW; break;
	}
	if (wanted == m_impl->cursorShape)
		return;
	m_impl->cursorShape = wanted;
	m_impl->cursorShown = -1;   // the library must be told again
	ApplyCursorVisibility();
}

bool WaylandWindow::GetClipboardText(std::string& utf8)
{
	utf8.clear();
	if (!m_impl || !m_impl->win || !m_impl->clipboardHasText)
		return false;
	utf8 = m_impl->clipboard;
	return true;
}

bool WaylandWindow::SetClipboardText(const std::string& utf8)
{
	if (!m_impl || !m_impl->win)
		return false;
	if (m_impl->win->setClipboardText(utf8) != nw::RequestResult::Accepted)
		return false;
	m_impl->clipboard = utf8;
	m_impl->clipboardHasText = true;
	return true;
}

void WaylandWindow::SetCursorImage(const uint32_t* argb, int w, int h, int hotX, int hotY)
{
	if (!m_impl || !m_impl->win)
		return;
	if (!argb) {
		m_impl->win->setCursorImage(nullptr, 0, 0, 0, 0);
		WLOG_INFO("WaylandWindow: default pointer restored");
		return;
	}
	const nw::RequestResult r = m_impl->win->setCursorImage(argb, w, h, hotX, hotY);
	if (r == nw::RequestResult::Accepted)
		WLOG_INFO("WaylandWindow: custom cursor image %dx%d, hotspot %d,%d", w, h, hotX, hotY);
	else
		WLOG_WARN("WaylandWindow: cursor image %dx%d not accepted (result=%d; at most 256x256, hotspot inside the image)",
		          w, h, static_cast<int>(r));
}

// ===========================================================================
// Quit, handle, keep-awake, icon, refresh
// ===========================================================================
void WaylandWindow::RequestQuit(int exitCode)
{
	if (!m_impl)
		return;
	m_impl->exitCode = exitCode;
	m_impl->quit = true;
}

int WaylandWindow::ExitCode() const { return m_impl ? m_impl->exitCode : 0; }

// The wl_surface*.
void* WaylandWindow::NativeHandle() const
{
	return (m_impl && m_impl->win) ? m_impl->win->nativeSurface() : nullptr;
}

// Keep the screen awake while the window is the active one.
void WaylandWindow::UpdateKeepAwake()
{
	Impl& s = *m_impl;
	if (!s.win || !s.config.keepAwakeWhileActive)
		return;
	const nw::RequestResult r = s.win->setIdleInhibited(s.state.focused);
	static bool logged = false;
	if (r != nw::RequestResult::Accepted && !logged) {
		logged = true;
		WLOG_INFO("WaylandWindow: idle inhibit not available (result=%d): the screen may blank while the window is active", static_cast<int>(r));
	}
}

void WaylandWindow::SetIcon(const uint32_t*, int, int)
{
	// The icon of a Wayland window is the one the compositor finds through the app
	// id, i.e. the installed .desktop file named WindowConfig::nativeClassName.
	if (m_impl && !m_impl->iconLogged) {
		m_impl->iconLogged = true;
		WLOG_INFO("WaylandWindow: SetIcon is not supported on Wayland (the icon comes from the .desktop file named by the app id) - ignored");
	}
}

double WaylandWindow::RefreshHz() const
{
	if (!m_impl || !m_impl->ctx || !m_impl->win)
		return 0.0;
	const std::vector<nw::Output> outs = m_impl->ctx->outputs();
	const nw::WindowState st = m_impl->win->state();
	// The output the window was last reported on, else the one it started on, else
	// the first that knows its refresh.
	if (!st.enteredOutputs.empty())
		for (const nw::Output& o : outs)
			if (o.id == st.enteredOutputs.back() && o.refreshMilliHz > 0)
				return o.refreshMilliHz / 1000.0;
	for (const nw::Output& o : outs)
		if (o.id == m_impl->startOutput && o.refreshMilliHz > 0)
			return o.refreshMilliHz / 1000.0;
	for (const nw::Output& o : outs)
		if (o.refreshMilliHz > 0)
			return o.refreshMilliHz / 1000.0;
	return 0.0;
}

// ===========================================================================
// OpenGL: nw::EglBinding
// ===========================================================================
void WaylandWindow::SetGlRequest(const LinuxGlRequest* request)
{
	if (!m_impl)
		m_impl.reset(new Impl());
	m_impl->haveGlRequest = (request != nullptr);
	if (request)
		m_impl->glRequest = *request;
}

bool WaylandWindow::GlCreateContext()
{
	if (!m_impl || !m_impl->win) {
		WLOG_ERROR("LinuxGl_CreateContext: no window yet");
		return false;
	}
	Impl& s = *m_impl;
	if (!s.haveGlRequest) {
		WLOG_ERROR("LinuxGl_CreateContext: no LinuxWindow_RequestGl before Create");
		return false;
	}
	if (s.egl)
		return true;
	nw::GlRequirements req;
	req.major = s.glRequest.major;
	req.minor = s.glRequest.minor;
	req.coreProfile = s.glRequest.coreProfile;
	req.depthBits = s.glRequest.depthBits;
	req.stencilBits = s.glRequest.stencilBits;
	req.samples = s.glRequest.samples;
	nw::Error err;
	s.egl = nw::EglBinding::create(s.win.get(), req, err);
	if (!s.egl) {
		WLOG_ERROR("EGL: cannot create the context (%d.%d %s, depth %d, stencil %d, samples %d): %s",
		           req.major, req.minor, req.coreProfile ? "core" : "compatibility", req.depthBits, req.stencilBits, req.samples,
		           err.message.empty() ? "unknown error" : err.message.c_str());
		return false;
	}
	WLOG_INFO("EGL: context %d.%d %s, depth %d, stencil %d, samples %d", req.major, req.minor,
	          req.coreProfile ? "core" : "compatibility", req.depthBits, req.stencilBits, req.samples);
	return true;
}

bool WaylandWindow::GlMakeCurrent()
{
	if (!m_impl || !m_impl->egl)
		return false;
	nw::Error err;
	if (!m_impl->egl->makeCurrent(err)) {
		WLOG_ERROR("EGL: makeCurrent failed: %s", err.message.c_str());
		return false;
	}
	return true;
}

void* WaylandWindow::GlGetProcAddress(const char* name)
{
	return (m_impl && m_impl->egl) ? m_impl->egl->getProcAddress(name) : nullptr;
}

void WaylandWindow::GlSetSwapInterval(int interval)
{
	if (!m_impl || !m_impl->egl)
		return;
	const int v = interval > 0 ? 1 : 0;   // the binding knows 0 and 1
	nw::Error err;
	// It applies to the current context's surface, so the context must be current.
	if (!m_impl->egl->makeCurrent(err) || !m_impl->egl->setSwapInterval(v, err))
		WLOG_WARN("WaylandWindow: setSwapInterval(%d) failed: %s", v, err.message.empty() ? "unknown error" : err.message.c_str());
}

void WaylandWindow::GlDestroyContext()
{
	if (m_impl)
		m_impl->egl.reset();
}

// ===========================================================================
// IPresentSurface
// ===========================================================================
void WaylandWindow::SwapBuffers()
{
	if (!m_impl || !m_impl->egl)
		return;
	Impl& s = *m_impl;
	// Diagnostic: a window that never presents looks the same as a window that
	// was never created.
	if (s.swapLogCount < 3) {
		++s.swapLogCount;
		WLOG_INFO("WaylandWindow: SwapBuffers #%d", s.swapLogCount);
	}
	nw::Error err;
	if (!s.egl->present(err)) {
		static int failures = 0;
		if (failures < 4) {
			++failures;
			WLOG_ERROR("EGL: present failed: %s", err.message.c_str());
		}
	}
}

void WaylandWindow::GetDrawableSize(int* w, int* h) const
{
	if (w) *w = 0;
	if (h) *h = 0;
	if (!m_impl || !m_impl->win)
		return;
	const nw::Size fb = m_impl->win->state().framebufferSize;
	if (w) *w = fb.width;
	if (h) *h = fb.height;
}

// Vulkan: the Wayland twin of X11Present's Xlib implementation.
//
// The window core already applies the buffer scale / viewport to the surface, so
// the swapchain only has to be the right size. The Vulkan WSI takes its extent
// from GetDrawableSize() whenever the surface reports currentExtent ==
// 0xFFFFFFFF - which is what Wayland WSI does, since the surface has no size of
// its own - and OnResize is the program's signal to rebuild it on every
// pixel-size change: a Wayland swapchain does NOT report OUT_OF_DATE.
const char* const* WaylandWindow::RequiredVkInstanceExtensions(uint32_t* count) const
{
	static const char* kExtensions[] = { "VK_KHR_surface", "VK_KHR_wayland_surface" };
	if (count)
		*count = 2;
	return kExtensions;
}

namespace {

// VkWaylandSurfaceCreateInfoKHR, declared here: the module includes no Vulkan header.
struct WaylandSurfaceCreateInfo {
	int         sType;   // VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR = 1000006000
	const void* pNext;
	unsigned    flags;
	void*       display; // wl_display*
	void*       surface; // wl_surface*
};

} // namespace

bool WaylandWindow::CreateVkSurface(void* instance, void* outSurface)
{
	void* display = (m_impl && m_impl->win) ? m_impl->win->nativeDisplay() : nullptr;
	void* surface = (m_impl && m_impl->win) ? m_impl->win->nativeSurface() : nullptr;
	if (!instance || !outSurface || !display || !surface) {
		WLOG_ERROR("CreateVkSurface: bad args or no window");
		return false;
	}

	// Runtime load, no link - same policy and same two names as the X11 side.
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
	typedef int (*PFNCreateWaylandSurface)(void*, const WaylandSurfaceCreateInfo*, const void*, void*);

	PFNGetInstanceProcAddr gipa = reinterpret_cast<PFNGetInstanceProcAddr>(dlsym(loader, "vkGetInstanceProcAddr"));
	PFNCreateWaylandSurface createWaylandSurface = gipa
		? reinterpret_cast<PFNCreateWaylandSurface>(gipa(instance, "vkCreateWaylandSurfaceKHR"))
		: nullptr;

	bool ok = false;
	if (createWaylandSurface) {
		// Both handles are BORROWED from native_window and valid until the window is
		// destroyed.
		WaylandSurfaceCreateInfo sci{ 1000006000, nullptr, 0, display, surface };
		const int r = createWaylandSurface(instance, &sci, nullptr, outSurface);
		ok = (r == 0);   // VK_SUCCESS
		if (!ok)
			WLOG_ERROR("CreateVkSurface: vkCreateWaylandSurfaceKHR failed (VkResult=%d)", r);
	} else {
		WLOG_ERROR("CreateVkSurface: vkCreateWaylandSurfaceKHR not available (driver missing VK_KHR_wayland_surface?)");
	}

	// Refcounted: the program holds its own handle on the loader for the session,
	// so dropping this reference does not unload the library.
	dlclose(loader);
	return ok;
}
