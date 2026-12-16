// ===========================================================================
// x11_cursor.cpp - see x11_cursor.h.
//
// Ported from AAE's linux_window.cpp (Impl cursor state and levers, the blank
// cursor, XFixes and XTEST use, the EnterNotify re-send, the grab retry and the
// capture priming, ForceCursorClipUpdate). The comments are the lessons: they
// are kept with the code they explain.
//
// The one deliberate difference from AAE: AAE ties hiding to the grab
// (want = clipEnabled && focused). Here hide and confine are separate states.
// ===========================================================================
#include "x11_cursor.h"

#include <X11/Xlib.h>
#include <X11/cursorfont.h>

#include <algorithm>
#include <cstring>

#include "linux_log.h"
#include "x11_libs.h"

namespace {

// The layout of libXcursor's XcursorImage (X11/Xcursor/Xcursor.h), declared by
// hand because the module includes no extension header. XcursorDim and
// XcursorPixel are 32 bit; pixels are premultiplied ARGB, as the contract's are.
struct XcursorImageLocal {
	uint32_t version;
	uint32_t size;     // nominal size for matching
	uint32_t width;
	uint32_t height;
	uint32_t xhot;
	uint32_t yhot;
	uint32_t delay;
	uint32_t* pixels;
};

// A 1x1 fully transparent cursor. X11 has no ShowCursor counter, so hiding is
// done by defining this cursor on the window and showing by undefining it.
// Created ONCE - making one per SetVisible call leaks an X server resource on
// every toggle, and callers do toggle per-frame.
Cursor MakeBlankCursor(Display* dpy, Window drawable)
{
	char zero[8] = { 0 };
	Pixmap pm = XCreateBitmapFromData(dpy, drawable, zero, 1, 1);
	XColor black{};
	Cursor c = XCreatePixmapCursor(dpy, pm, pm, &black, &black, 0, 0);
	XFreePixmap(dpy, pm);
	return c;
}

// A shape's cursor: from the user's cursor theme when libXcursor is there (the
// first name is the CSS one, the others what older themes call it), else from
// the X server's own cursor font. 0 for the arrow: the default pointer.
Cursor MakeShapeCursor(Display* dpy, const X11Libs* libs, PointerShape shape)
{
	struct Entry { PointerShape shape; const char* names[4]; unsigned fontGlyph; };
	static const Entry entries[] = {
		{ PointerShape::TextBeam,   { "text", "xterm", "ibeam", nullptr },                      XC_xterm },
		{ PointerShape::ResizeH,    { "ew-resize", "sb_h_double_arrow", "size_hor", nullptr },  XC_sb_h_double_arrow },
		{ PointerShape::ResizeV,    { "ns-resize", "sb_v_double_arrow", "size_ver", nullptr },  XC_sb_v_double_arrow },
		{ PointerShape::Move,       { "move", "fleur", "size_all", nullptr },                   XC_fleur },
		{ PointerShape::ResizeNWSE, { "nwse-resize", "size_fdiag", "bd_double_arrow", nullptr }, XC_bottom_right_corner },
		{ PointerShape::ResizeNESW, { "nesw-resize", "size_bdiag", "fd_double_arrow", nullptr }, XC_bottom_left_corner },
	};
	for (const Entry& e : entries) {
		if (e.shape != shape)
			continue;
		if (libs && libs->xcursor && libs->XcursorLibraryLoadCursor)
			for (int i = 0; e.names[i]; ++i)
				if (Cursor c = libs->XcursorLibraryLoadCursor(dpy, e.names[i]))
					return c;
		return XCreateFontCursor(dpy, e.fontGlyph);
	}
	return 0;
}

// Both grab and active-grab-change use this mask: the window still gets its
// own button and motion events.
constexpr unsigned kGrabMask = ButtonPressMask | ButtonReleaseMask | PointerMotionMask;

} // namespace

void X11Cursor::Init(_XDisplay* dpy, unsigned long root, const X11Libs& libs)
{
	*this = X11Cursor{};   // a second Create starts from nothing
	m_dpy = dpy;
	m_root = root;
	m_libs = &libs;
	// Created HERE, from the root drawable, so it can be handed to XCreateWindow
	// as the window's own cursor attribute when the window starts hidden.
	m_blank = MakeBlankCursor(dpy, root);
}

// This is what makes hiding immune to startup timing, and it is the third
// attempt at this bug. Applying it afterwards with XDefineCursor is a request
// the server acts on when it next evaluates the pointer over this window, and on
// SteamOS/gamescope that did not happen until the mouse was physically moved:
// nothing else here generates a pointer event, because motion otherwise arrives
// only through the grab we are still trying to take. Worse, the one XDefineCursor
// we did issue went out while the window was still IsUnmapped, and a state guard
// then suppressed every later attempt as redundant.
//
// A window CREATED with the attribute has never had any other cursor to show, so
// there is no event to wait for and no state to re-assert.
unsigned long X11Cursor::CreationCursor(bool startHidden) const
{
	return startHidden ? m_blank : 0;
}

void X11Cursor::Attach(unsigned long win, bool startHidden, bool startConfined, bool clipAllowed)
{
	m_win = win;
	m_visible = !startHidden;
	m_clipEnabled = startConfined;
	m_clipAllowed = clipAllowed;
	m_focused = true;

	// The window was created WITH the blank cursor when it starts hidden, so the
	// state has to say so. Left at "visible" it would describe a cursor that is
	// not on screen, and showing it again would early-out as "already visible"
	// and never issue the XUndefineCursor, making the release silently do nothing.
	m_applied = Hidden();
	m_grabPending = false;

	// Bring up the display-level hide and the root cursor right now, before the
	// map, rather than waiting for a frame that will not run until the whole
	// program has finished initialising. Everything tried before this operated on
	// our window's cursor attribute, which gamescope is free to ignore because it
	// draws its own pointer overlay - and did, even with the grab held.
	if (m_applied)
		ApplyLevers();

	// Set AFTER the window is made, so the priming frames span the window settling
	// into its final size rather than being spent on one it briefly was. These are
	// VIEWABLE frames - OnViewableFrame does not run until the server says the
	// window is on screen, so the budget cannot be burnt through while it is still
	// unmapped. A visible, free pointer is left where it is: no priming.
	m_primeFrames = (startHidden || (startConfined && clipAllowed)) ? 10 : 0;
	m_warped = false;
	m_enterSeen = false;
}

bool X11Cursor::Hidden() const { return !m_visible && m_focused; }
bool X11Cursor::GrabHeld() const { return m_grabHeld; }
bool X11Cursor::Confined() const { return m_clipEnabled && m_clipAllowed && m_focused; }

bool X11Cursor::NeedsViewableFrame() const
{
	return m_win && (m_primeFrames > 0 || m_grabPending);
}

// Hide/show are REFERENCE COUNTED per client by the server: N hides need N
// shows. The priming loop re-applies every frame, so this must only act on a
// transition - counting up ten times and back once would leave the pointer
// hidden for good, including after the program shows it again.
void X11Cursor::ApplyXfixes(bool hide)
{
	if (!m_libs || !m_libs->xfixes || hide == m_fixesHidden)
		return;
	if (hide) m_libs->XFixesHideCursor(m_dpy, m_win);
	else      m_libs->XFixesShowCursor(m_dpy, m_win);
	m_fixesHidden = hide;
}

// The ROOT window's cursor, which is a different lever from our own window's. A
// window that defines no cursor of its own inherits its parent's, up to the root,
// so setting it there covers the case where the pointer is not being treated as
// "inside" our surface at all - which is exactly the state XWayland leaves us in
// before it grants pointer focus.
//
// MUST be restored. Unlike our own window, the root outlives this process, so a
// blank cursor left on it is a desktop with no pointer. Shutdown() restores it,
// and a hard crash is the one case that would leave it set (Linux_EmergencyRestore
// undoes it) - recoverable by any app that sets its own cursor, but worth knowing.
void X11Cursor::ApplyRootCursor(bool hide)
{
	if (!m_dpy || !m_root || hide == m_rootCursorSet)
		return;
	if (hide) XDefineCursor(m_dpy, m_root, m_blank);
	else      XUndefineCursor(m_dpy, m_root);
	m_rootCursorSet = hide;
}

// What a visible cursor looks like: the program's image, else its shape, else
// the default pointer.
void X11Cursor::DefineVisibleCursor()
{
	if (m_image)      XDefineCursor(m_dpy, m_win, m_image);
	else if (m_shape) XDefineCursor(m_dpy, m_win, m_shape);
	else              XUndefineCursor(m_dpy, m_win);
}

// Issues the cursor attribute UNCONDITIONALLY, unlike the state-guarded setters,
// which early-out when the state already matches. The priming retry needs to
// re-send a request the server has already been given, so it cannot go through
// the state-guarded path.
//
// A cursor image replaces the window's NORMAL cursor only: hidden always means
// the blank cursor, and showing again returns to the image.
void X11Cursor::ApplyLevers()
{
	if (!m_dpy || !m_win)
		return;
	const bool hide = Hidden();
	if (hide) XDefineCursor(m_dpy, m_win, m_blank);
	else      DefineVisibleCursor();
	ApplyRootCursor(hide);
	ApplyXfixes(hide);
	XFlush(m_dpy);
}

// XTEST, also loaded at runtime: the "wiggle the mouse for them" fallback.
//
// XWarpPointer is not enough under XWayland - Wayland gives ordinary clients no
// way to move the pointer, so a warp is close to a no-op there and the log showed
// it changing nothing. XTEST is different: it injects motion through the server's
// input path, which is the same road real device input travels, so the compositor
// processes it as genuine movement and finally sends the pointer-enter that makes
// a cursor change legal.
//
// One pixel out and one pixel back, so the pointer ends where it started.
void X11Cursor::Wiggle()
{
	if (!m_libs || !m_libs->xtest)
		return;
	m_libs->XTestFakeRelativeMotionEvent(m_dpy, 1, 0, 0);
	m_libs->XTestFakeRelativeMotionEvent(m_dpy, -1, 0, 0);
	XFlush(m_dpy);
}

void X11Cursor::SetVisible(bool visible)
{
	if (!m_dpy || visible == m_visible)
		return;
	m_visible = visible;
	Update();
}

void X11Cursor::SetClipEnabled(bool enable)
{
	m_clipEnabled = enable;
	if (enable && !m_clipAllowed && !m_loggedClipDenied) {
		m_loggedClipDenied = true;
		WLOG_INFO("LinuxWindow: cursor confinement requested but cursorClipAllowed is false - ignored");
	}
	Update();
}

void X11Cursor::SetFocused(bool focused)
{
	m_focused = focused;
	// Focus lost: the grab is dropped and a hidden cursor is shown, so the desktop
	// never loses its pointer over our window. Focus regained: both come back.
	Update();
}

void X11Cursor::OnEnter()
{
	// The first moment a Wayland compositor will accept a cursor change for this
	// surface. Re-send unconditionally - going through SetVisible would early-out,
	// because the state has said "hidden" since before the window was even mapped.
	if (!m_enterSeen) {
		m_enterSeen = true;
		WLOG_INFO("LinuxWindow: pointer entered - re-asserting cursor (cursorVisible=%d)",
		          m_visible ? 1 : 0);
	}
	ApplyLevers();
	// Confinement enabled but lost: the enter asks for it again.
	if (Confined() && !m_grabHeld)
		Update();
}

// Not game input - window management. Win32 re-requests confinement on a click
// when it is enabled and lost, and never turns it on: that is the program's call
// (it enables it when it wants the mouse captured).
void X11Cursor::OnClick()
{
	if (m_clipEnabled && m_clipAllowed && !m_grabHeld)
		Update();
}

void X11Cursor::Reapply()
{
	Update();
}

// Grab-cursor argument: blank when hidden, else None.
//
// Hiding does not ride on the grab: the window's own cursor attribute (and the
// root and XFixes levers) have no such dependency - the server applies them
// whenever the pointer is over our window, grab or no grab. That is also the
// closer analogue of ShowCursor(FALSE), which likewise owes nothing to ClipCursor.
// The grab cursor is only the last line of defence where the window attribute
// would not reach, so it follows the hidden state.
void X11Cursor::Update()
{
	if (!m_dpy || !m_win)
		return;

	// Visibility FIRST, and independently of the grab. The grab genuinely does
	// fail, both at startup (see OnViewableFrame) and any time another client
	// already holds one. The pointer stayed a visible arrow until something
	// unrelated happened to re-trigger this function. Acting on transitions costs
	// no X traffic when called on every retry.
	const bool hide = Hidden();
	const bool hideChanged = (hide != m_applied);
	if (hideChanged) {
		m_applied = hide;
		ApplyLevers();
	}

	const bool want = Confined();
	if (want && !m_grabHeld) {
		// confine_to = our window is the closest X11 has to ClipCursor.
		// owner_events=True so the app still receives its own events normally.
		const int r = XGrabPointer(m_dpy, m_win, True, kGrabMask, GrabModeAsync, GrabModeAsync,
		                           m_win, hide ? m_blank : None, CurrentTime);
		if (r == GrabSuccess) {
			m_grabHeld = true;
			if (m_grabPending)
				WLOG_INFO("LinuxWindow: pointer grab acquired on retry");
		} else if (!m_grabPending) {
			// Logged once per pending run, not once per frame - the pump retries
			// this every frame until it takes.
			WLOG_INFO("LinuxWindow: XGrabPointer failed (%d); not yet confined - retrying", r);
		}
	} else if (!want && m_grabHeld) {
		XUngrabPointer(m_dpy, CurrentTime);
		m_grabHeld = false;
	} else if (want && m_grabHeld && hideChanged) {
		// The grab cursor was chosen when the grab was taken; keep it in step with
		// the hidden state, or showing the cursor would leave it blank for as long
		// as the grab lasts.
		XChangeActivePointerGrab(m_dpy, kGrabMask, hide ? m_blank : None, CurrentTime);
		XFlush(m_dpy);
	}

	// Drives the retry in OnViewableFrame. Also self-clearing: once confinement is
	// no longer wanted (disabled, focus lost) the retry stops on its own.
	m_grabPending = want && !m_grabHeld;
}

// Retry a grab that was asked for but could not be taken yet, then capture
// priming.
//
// THIS is what fixes capture-at-startup. The program enables confinement
// immediately after Create() returns, and at that moment the window may still be
// IsUnmapped: XMapWindow is asynchronous with respect to the WINDOW MANAGER, and
// the XSync in Create() only waits for our own requests, not for the WM's
// reparent+map. XGrabPointer on a window that is not viewable fails with
// GrabNotViewable, so the very first capture of every session was silently
// dropped - measured, not assumed.
//
// Retrying here rather than sleeping for the WM keeps it general: it also covers
// AlreadyGrabbed, which is what happens when another client holds a grab (a menu
// is open, a WM is mid-drag) at the moment we ask.
//
// Priming: warp the pointer into the window, then re-assert the whole
// hide-and-confine for a few VIEWABLE frames.
//
// A first attempt at this re-sent only the cursor attribute, for five frames
// counted from the end of Create(). It changed nothing on SteamOS, for two
// separate reasons:
//
// 1. Those frames were spent while the window was still IsUnmapped - the very
//    asynchrony documented above. A cursor attribute set then has no window on
//    screen to apply to, so all five were wasted before anything was visible. The
//    count is now gated on IsViewable.
//
// 2. Re-sending the attribute could never restore CAPTURE, only hiding. Capture
//    is the grab. Priming now runs the whole Update, so hide and grab are
//    re-tried together.
//
// The warp is the actual mechanism, and it is what the user was doing by hand.
// The window selects no PointerMotionMask: pointer motion reaches us only through
// the grab we are trying to take. So under gamescope there was no pointer event
// for the compositor to act on and no way for us to provoke one, and everything
// stayed stuck until the mouse was physically moved. XWarpPointer generates that
// event ourselves, and lands the pointer inside our window, which is also the
// only place the cursor attribute applies.
//
// Warping is safe here: priming runs only when the window started hidden or
// confined, and the program has said it wants the pointer.
void X11Cursor::OnViewableFrame(int w, int h)
{
	if (!m_dpy || !m_win)
		return;

	if (m_grabPending)
		Update();

	if (m_primeFrames <= 0)
		return;

	if (!m_warped) {
		m_warped = true;

		// If the compositor has not handed us focus by the time the window is on
		// screen, ask for it once. Update gates BOTH hiding and the grab on
		// `focused`, so an unfocused window spends every priming frame deciding it
		// does not want the pointer - and the FocusOut logged during startup shows
		// this is not hypothetical. Safe here because the caller checked IsViewable;
		// XSetInputFocus on an unviewable window is a BadMatch.
		if (!m_focused) {
			XSetInputFocus(m_dpy, m_win, RevertToParent, CurrentTime);
			WLOG_INFO("LinuxWindow: unfocused at priming - requested input focus");
		}

		XWarpPointer(m_dpy, None, m_win, 0, 0, 0, 0, w / 2, h / 2);
		XFlush(m_dpy);

		// And a real one-pixel nudge through XTEST. The warp above is the
		// native-X11 answer and is ignored under XWayland; this is the same idea
		// expressed as INPUT rather than as a position change, which is the only
		// version a Wayland compositor acts on. Harmless where the warp already
		// worked - the pointer ends exactly where it started.
		Wiggle();
		WLOG_INFO("LinuxWindow: primed capture - pointer warped to %d,%d (clipEnabled=%d focused=%d)",
		          w / 2, h / 2, m_clipEnabled ? 1 : 0, m_focused ? 1 : 0);
	}

	--m_primeFrames;
	Update();

	// And re-send the attribute UNCONDITIONALLY. Update goes through the state
	// guard, which early-outs when the state already matches - and it always does
	// by this point, because the hide was recorded back when the window was still
	// unmapped. That guard silently swallowed every priming attempt in the previous
	// build: the log showed the cursor hidden and the grab held while an arrow was
	// still on screen, because no XDefineCursor had been sent since the window
	// became viewable.
	ApplyLevers();

	// Compositor still has not sent a pointer-enter with two frames of priming
	// left? Nudge again. Under XWayland the enter is the only thing that makes a
	// cursor change legal, and one nudge during the window's first viewable frame
	// can land before the compositor is ready to act on it.
	if (m_primeFrames <= 2 && !m_enterSeen)
		Wiggle();

	if (m_primeFrames == 0)
		WLOG_INFO("LinuxWindow: priming done - cursorVisible=%d clipActive=%d enterSeen=%d",
		          m_visible ? 1 : 0, m_grabHeld ? 1 : 0, m_enterSeen ? 1 : 0);
}

void X11Cursor::SetImage(const uint32_t* argb, int w, int h, int hotX, int hotY)
{
	if (!m_dpy || !m_win)
		return;
	if (!m_libs || !m_libs->xcursor) {
		// Without libXcursor there is no ARGB cursor: the default pointer stays.
		if (!m_loggedXcursor) {
			m_loggedXcursor = true;
			WLOG_INFO("SetCursorImage: libXcursor is not available; the default pointer stays");
		}
		return;
	}

	Cursor made = 0;
	if (argb && w > 0 && h > 0) {
		void* raw = m_libs->XcursorImageCreate(w, h);
		if (!raw) {
			WLOG_WARN("SetCursorImage: XcursorImageCreate(%d, %d) failed; the pointer is unchanged", w, h);
			return;
		}
		XcursorImageLocal* im = static_cast<XcursorImageLocal*>(raw);
		im->size = static_cast<uint32_t>(std::max(w, h));
		im->xhot = static_cast<uint32_t>(std::min(std::max(hotX, 0), w - 1));
		im->yhot = static_cast<uint32_t>(std::min(std::max(hotY, 0), h - 1));
		im->delay = 0;
		std::memcpy(im->pixels, argb, static_cast<size_t>(w) * static_cast<size_t>(h) * sizeof(uint32_t));
		made = m_libs->XcursorImageLoadCursor(m_dpy, im);
		m_libs->XcursorImageDestroy(im);
		if (!made) {
			WLOG_WARN("SetCursorImage: XcursorImageLoadCursor failed; the pointer is unchanged");
			return;
		}
	}

	const Cursor old = m_image;
	m_image = made;
	ApplyLevers();   // defines the new image, or the default when nullptr, unless hidden
	if (old)
		XFreeCursor(m_dpy, old);
}

// Only the visible cursor is defined here, with no lever and no priming: a
// hidden cursor just remembers the shape, and ApplyLevers shows it later.
void X11Cursor::SetShape(PointerShape shape)
{
	if (!m_dpy || !m_win)
		return;
	const int i = static_cast<int>(shape);
	if (i < 0 || i >= kShapes)
		return;
	if (shape != PointerShape::Arrow && !m_shapeCursors[i])
		m_shapeCursors[i] = MakeShapeCursor(m_dpy, m_libs, shape);
	const unsigned long wanted = m_shapeCursors[i];   // the arrow's stays 0
	if (wanted == m_shape)
		return;
	m_shape = wanted;
	if (!Hidden()) {
		DefineVisibleCursor();
		XFlush(m_dpy);
	}
}

void X11Cursor::Shutdown()
{
	if (!m_dpy)
		return;

	if (m_grabHeld)
		XUngrabPointer(m_dpy, CurrentTime);
	m_grabHeld = false;
	m_grabPending = false;
	// Balance the XFixes hide before the window goes away. The server drops it when
	// the client disconnects anyway, but not doing it leaves the desktop without a
	// pointer for however long teardown takes.
	ApplyXfixes(false);
	// Before the cursor is freed, and before the display closes: hand the desktop
	// its pointer back. Leaving a blank cursor on the root is not our window's
	// problem to inherit - it is everyone's.
	ApplyRootCursor(false);
	XFlush(m_dpy);
	if (m_blank) XFreeCursor(m_dpy, m_blank);
	if (m_image) XFreeCursor(m_dpy, m_image);
	for (unsigned long& c : m_shapeCursors) {
		if (c) XFreeCursor(m_dpy, c);
		c = 0;
	}
	m_shape = 0;
	m_blank = 0;
	m_image = 0;
	m_win = 0;
	m_dpy = nullptr;
}
