#pragma once
// ===========================================================================
// x11_text.h - typed text on X11: an XIM input context, with a Latin-1
// XLookupString fallback.
//
// NO Xlib IN THIS HEADER (see x11_window.h): handles are unsigned long or
// void*, and the Xlib types behind them are named in x11_text.cpp.
//
// Locale. XOpenIM in the "C" locale gives a Latin-1-only input method, so Init
// sets LC_CTYPE from the environment (setlocale(LC_CTYPE, "")) when, and only
// when, the program has not chosen one itself (it is still "C" or "POSIX").
// That is a process-wide setting; it is the one thing this module changes
// outside its own window, it is limited to character classification, and the
// line logged by Init says what text input ended up using.
// ===========================================================================
#include <cstdint>

struct _XDisplay;

class X11Text {
public:
	// Opens the input method and a context for the window. True when a context
	// exists; false means key events are turned into text with XLookupString
	// (Latin-1). Either way the object is usable.
	bool Init(_XDisplay* dpy, unsigned long win);

	// XFilterEvent(event, None): true when the input method consumed the event
	// (a compose or dead key in progress). Call it for every event, first.
	bool Filter(void* xevent);

	void FocusGained();   // XSetICFocus (not FocusIn: Xlib #defines that name)
	void FocusLost();     // XUnsetICFocus

	// The text of a KeyPress as UTF-16 units, at most `max`. Control characters
	// are not included. *outSym (when not null) receives the keysym, 0 if none.
	// xkeyEvent is an XKeyEvent*.
	int Lookup(void* xkeyEvent, uint32_t* utf16, int max, unsigned long* outSym);

	bool HasContext() const { return m_ic != nullptr; }

	void Shutdown();

private:
	_XDisplay* m_dpy = nullptr;
	void*      m_im = nullptr;   // XIM
	void*      m_ic = nullptr;   // XIC
};
