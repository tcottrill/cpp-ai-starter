#pragma once
// ===========================================================================
// x11_cursor.h - the X11 cursor unit: hiding, confining, priming, restoring.
//
// Ported whole from AAE's linux_window.cpp, where every layer answers a failure
// seen on a real machine (SteamOS gamescope, Plasma on XWayland). Do not drop a
// lever because it looks redundant: each one is the only thing that works on
// some compositor. The levers and the failure each answers are written beside
// the code in x11_cursor.cpp.
//
// Hide and confine are SEPARATE states (AAE tied hiding to the grab):
//   hidden   = !visible && focused
//   confined = clipEnabled && clipAllowed && focused
//
// NO Xlib IN THIS HEADER (see x11_window.h): handles are unsigned long.
// ===========================================================================
#include <cstdint>

#include "sys_window.h"   // PointerShape

struct _XDisplay;
struct X11Libs;

class X11Cursor {
public:
	// Makes the blank cursor. Call once, before the window exists.
	void Init(_XDisplay* dpy, unsigned long root, const X11Libs& libs);

	// For XSetWindowAttributes.cursor: the blank cursor when the window starts
	// hidden, else None (0).
	unsigned long CreationCursor(bool startHidden) const;

	// The window exists (not yet mapped is fine). Records the starting state,
	// and when it is hidden applies every hide lever now.
	void Attach(unsigned long win, bool startHidden, bool startConfined, bool clipAllowed);

	void SetVisible(bool visible);
	void SetClipEnabled(bool enable);
	void SetFocused(bool focused);

	// Premultiplied ARGB, top row first, copied. nullptr restores the default.
	void SetImage(const uint32_t* argb, int w, int h, int hotX, int hotY);

	// The standard pointer shown when the cursor is visible and no image is set.
	// Never touches the hide levers.
	void SetShape(PointerShape shape);

	// EnterNotify: re-sends the cursor unconditionally.
	void OnEnter();

	// A left or right click in the window. Never turns confinement on; when it
	// is on and the grab is lost, asks for it again.
	void OnClick();

	// True while OnViewableFrame has work (priming frames left, or a grab that
	// was asked for and not yet held). Lets the window skip the map-state query
	// on the many frames when there is nothing to do.
	bool NeedsViewableFrame() const;

	// Called once per pump while the window is viewable: grab retry and priming.
	void OnViewableFrame(int w, int h);

	// ForceCursorClipUpdate.
	void Reapply();

	bool Hidden() const;      // effective: !visible && focused
	bool GrabHeld() const;

	// Ungrab, XFixes show, root cursor back, free the cursors.
	void Shutdown();

private:
	bool Confined() const;
	void ApplyLevers();
	void DefineVisibleCursor();
	void ApplyXfixes(bool hide);
	void ApplyRootCursor(bool hide);
	void Update();
	void Wiggle();

	_XDisplay*     m_dpy = nullptr;
	unsigned long  m_root = 0;
	unsigned long  m_win = 0;
	const X11Libs* m_libs = nullptr;

	unsigned long m_blank = 0;      // 1x1 transparent, created once (see Init)
	unsigned long m_image = 0;      // the program's cursor image, 0 = default pointer

	static constexpr int kShapes = static_cast<int>(PointerShape::ResizeNESW) + 1;
	unsigned long m_shapeCursors[kShapes] = {};   // made on first use, freed in Shutdown
	unsigned long m_shape = 0;      // the one in use, 0 = default pointer

	bool m_visible = true;          // what the program asked for
	bool m_clipEnabled = false;
	bool m_clipAllowed = true;      // false is final, as on Windows
	bool m_focused = true;          // assumed until a FocusOut says otherwise (AAE)
	bool m_applied = false;         // the hidden state the levers were last set to

	bool m_grabHeld = false;
	bool m_grabPending = false;     // grab wanted but not held: retried every viewable pump
	bool m_fixesHidden = false;
	bool m_rootCursorSet = false;

	int  m_primeFrames = 0;
	bool m_warped = false;
	bool m_enterSeen = false;

	bool m_loggedXcursor = false;
	bool m_loggedClipDenied = false;
};
