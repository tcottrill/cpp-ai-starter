// ===========================================================================
// x11_input.cpp - keyboard, text, pointer and raw motion for the X11 window.
//
// New code (not ported from an earlier program): the translation of X events into
// the IWindowEvents calls of sys_window.h, the held-key and held-button tables
// that let a focus loss release everything (the same behavior as
// win32_window.cpp's ReleaseHeldInput), XIM text through x11_text.cpp, and
// XInput2 raw motion.
//
// x11_window.cpp routes events here; nothing in this file touches window
// management except Alt+Enter, which the window consumes.
//
// XInput2 is reached through dlopen (x11_libs.h) and its few structs and
// constants are declared below by hand, copied from X11/extensions/XInput2.h
// and XI2.h: the module includes no extension header.
// ===========================================================================
#include "x11_window.h"

#include <X11/Xlib.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>

#include <cstring>

#include "linux_keys.h"
#include "linux_log.h"
#include "window_keys.h"
#include "x11_libs.h"

namespace {

// ---- XInput2, by hand (XI2.h, XInput2.h) ----------------------------------
constexpr int kXIAllMasterDevices = 1;   // XIAllMasterDevices
constexpr int kXI_RawMotion = 17;        // XI_RawMotion

struct XIEventMaskX {                    // XIEventMask
	int            deviceid;
	int            mask_len;
	unsigned char* mask;
};

struct XIValuatorStateX {                // XIValuatorState
	int            mask_len;
	unsigned char* mask;
	double*        values;
};

struct XIRawEventX {                     // XIRawEvent
	int             type;                // GenericEvent
	unsigned long   serial;
	Bool            send_event;
	Display*        display;
	int             extension;
	int             evtype;              // XI_RawMotion
	Time            time;
	int             deviceid;
	int             sourceid;
	int             detail;
	int             flags;
	XIValuatorStateX valuators;
	double*         raw_values;          // only the valuators whose mask bit is set, in order
};

inline void XISetMaskX(unsigned char* mask, int event) { mask[event >> 3] = static_cast<unsigned char>(mask[event >> 3] | (1 << (event & 7))); }
inline bool XIMaskIsSetX(const unsigned char* mask, int event) { return (mask[event >> 3] & (1 << (event & 7))) != 0; }
constexpr int XIMaskLenX(int event) { return (event >> 3) + 1; }

// X button numbers (X.h numbering): 1 left, 2 middle, 3 right, 4..7 wheel, 8 and 9 the side buttons.
bool ToPointerButton(unsigned xbutton, PointerButton* out)
{
	switch (xbutton) {
	case 1: *out = PointerButton::Left;   return true;
	case 2: *out = PointerButton::Middle; return true;
	case 3: *out = PointerButton::Right;  return true;
	case 8: *out = PointerButton::X1;     return true;
	case 9: *out = PointerButton::X2;     return true;
	default: return false;
	}
}

} // namespace

void X11Window::InitInput()
{
	std::memset(m_keyState, 0, sizeof(m_keyState));
	std::memset(m_keyWKey, 0, sizeof(m_keyWKey));
	std::memset(m_buttonHeld, 0, sizeof(m_buttonHeld));
	m_pointerInside = false;
	m_rawMotion = false;
	m_unknownKeyLog = 0;

	// Detectable auto-repeat: a held key sends KeyPress again without a KeyRelease
	// between, which is what makes the repeat flag knowable. Without it the server
	// sends release/press pairs and every repeat would look like a fresh press.
	Bool supported = False;
	XkbSetDetectableAutoRepeat(m_dpy, True, &supported);
	WLOG_INFO("LinuxWindow: key repeat: detectable auto-repeat %s", supported ? "on" : "NOT supported (repeats will not carry the repeat flag)");

	m_text.Init(m_dpy, m_win);

	// Raw motion: XI_RawMotion from every master pointer, selected on the root
	// (raw events exist only there). It is reported to the program only while the
	// window has the focus (HandleGeneric).
	const X11Libs& libs = X11Libs_Get(m_dpy);
	if (libs.xi2 && libs.XISelectEvents) {
		unsigned char bits[XIMaskLenX(kXI_RawMotion)] = {};
		XISetMaskX(bits, kXI_RawMotion);
		XIEventMaskX em{ kXIAllMasterDevices, static_cast<int>(sizeof(bits)), bits };
		libs.XISelectEvents(m_dpy, m_root, &em, 1);
		XFlush(m_dpy);
		m_xi2Opcode = libs.xi2Opcode;
		m_rawMotion = true;
		WLOG_INFO("LinuxWindow: raw motion: XInput2 %d.%d, XI_RawMotion selected on the root (OnPointerRelative while focused)",
		          libs.xi2Major, libs.xi2Minor);
	} else {
		WLOG_INFO("LinuxWindow: raw motion: XInput2 not available - OnPointerRelative will not be sent");
	}
}

void X11Window::ShutdownInput()
{
	m_text.Shutdown();
	std::memset(m_keyState, 0, sizeof(m_keyState));
	std::memset(m_buttonHeld, 0, sizeof(m_buttonHeld));
	m_pointerInside = false;
	m_rawMotion = false;
}

// Everything the program was told is down is told up, keys then buttons, so
// nothing stays stuck. The caller then sends OnFocusChanged(false).
void X11Window::ReleaseHeldInput()
{
	for (unsigned kc = 0; kc < 256; ++kc) {
		if (m_keyState[kc] == 1)
			Events().OnKeyUp(m_keyWKey[kc]);
		m_keyState[kc] = 0;
	}
	int px = 0, py = 0;
	bool havePos = false;
	for (int b = 0; b < 5; ++b) {
		if (!m_buttonHeld[b])
			continue;
		m_buttonHeld[b] = false;
		if (!havePos) {
			GetMousePos(&px, &py);
			havePos = true;
		}
		Events().OnPointerButton(static_cast<PointerButton>(b), false, px, py);
	}
}

void X11Window::HandleKey(const _XEvent& ev, bool press)
{
	const XKeyEvent& k = ev.xkey;
	if (k.window != m_win || k.keycode >= 256)
		return;
	const unsigned kc = k.keycode;

	// Group 0, level 0: the key's own meaning, whatever shift state or layout group
	// is active. The evdev code is the fallback for keysyms the table lacks.
	const KeySym base = XkbKeycodeToKeysym(m_dpy, static_cast<KeyCode>(kc), 0, 0);
	const uint32_t wkey = LinuxKeyToWKey(static_cast<uint32_t>(base), kc >= 8 ? kc - 8 : 0);

	if (!press) {
		const unsigned char was = m_keyState[kc];
		const uint32_t reported = m_keyWKey[kc];
		m_keyState[kc] = 0;
		if (was == 1)
			Events().OnKeyUp(reported);
		else if (was == 0 && wkey)
			Events().OnKeyUp(wkey);   // down before the window had the focus: "not held" is all it means
		return;                       // was == 2: the window consumed the press, so there is nothing to release
	}

	const bool repeat = m_keyState[kc] != 0;

	// Alt+Enter is the window's: it toggles fullscreen and the program sees
	// neither the key nor any text. A repeat of the held chord does not toggle again.
	if (wkey == WKEY_RETURN && (k.state & Mod1Mask) && m_config.altEnterTogglesFullscreen) {
		m_keyState[kc] = 2;
		m_keyWKey[kc] = wkey;
		if (!repeat)
			ToggleBorderlessFullscreen();
		return;
	}

	bool consumed = false;
	if (wkey) {
		m_keyState[kc] = 1;
		m_keyWKey[kc] = wkey;
		consumed = Events().OnKeyDown(wkey, repeat);
	} else if (m_unknownKeyLog < 4) {
		++m_unknownKeyLog;
		WLOG_INFO("LinuxWindow: key with no WKEY (keycode %u, keysym 0x%lx): not reported as a key", kc,
		          static_cast<unsigned long>(base));
	}

	// Text: after the key down, and not when the program took the key or Control
	// or Alt is held (a shortcut is not typing).
	if (consumed || (k.state & (ControlMask | Mod1Mask)))
		return;
	XKeyEvent copy = k;
	uint32_t units[16];
	const int n = m_text.Lookup(&copy, units, 16, nullptr);
	for (int i = 0; i < n; ++i)
		Events().OnTextInput(units[i]);
}

void X11Window::HandleButton(const _XEvent& ev, bool press)
{
	const XButtonEvent& b = ev.xbutton;
	if (b.window != m_win)
		return;

	// The wheel: buttons 4 and 5 are vertical, 6 and 7 horizontal. A step is sent
	// on the press only; the release carries nothing.
	if (b.button >= 4 && b.button <= 7) {
		if (!press)
			return;
		switch (b.button) {
		case 4: Events().OnPointerWheel(0.0, 1.0);  break;
		case 5: Events().OnPointerWheel(0.0, -1.0); break;
		case 6: Events().OnPointerWheel(-1.0, 0.0); break;
		default: Events().OnPointerWheel(1.0, 0.0); break;
		}
		return;
	}

	PointerButton button;
	if (!ToPointerButton(b.button, &button))
		return;
	const int index = static_cast<int>(button);
	if (press) {
		m_buttonHeld[index] = true;
	} else {
		// A release the focus loss already reported (the server still sends the real
		// one) is not reported twice.
		if (!m_buttonHeld[index])
			return;
		m_buttonHeld[index] = false;
	}
	Events().OnPointerButton(button, press, b.x, b.y);
}

void X11Window::HandleMotion(const _XEvent& ev)
{
	if (ev.xmotion.window == m_win)
		Events().OnPointerMove(ev.xmotion.x, ev.xmotion.y);
}

// Enter and leave, whatever the mode: a grab the window takes on its own pointer
// produces crossings too, and they say where the pointer really is. Moving into
// a child window (none here) is still inside.
void X11Window::HandleCrossing(const _XEvent& ev)
{
	const XCrossingEvent& c = ev.xcrossing;
	if (c.window != m_win || c.detail == NotifyInferior)
		return;
	const bool inside = (c.type == EnterNotify);
	if (inside == m_pointerInside)
		return;
	m_pointerInside = inside;
	Events().OnPointerHover(inside);
}

// GenericEvent: only XI_RawMotion is selected. The data is fetched and freed
// whether or not it is used.
void X11Window::HandleGeneric(_XEvent& ev)
{
	if (!m_rawMotion || ev.xcookie.extension != m_xi2Opcode)
		return;
	if (!XGetEventData(m_dpy, &ev.xcookie))
		return;
	if (ev.xcookie.evtype == kXI_RawMotion && m_state.focused) {
		const XIRawEventX* raw = static_cast<const XIRawEventX*>(ev.xcookie.data);
		double dx = 0.0, dy = 0.0;
		int index = 0;   // raw_values holds only the valuators whose mask bit is set, in order
		for (int bit = 0; bit < raw->valuators.mask_len * 8; ++bit) {
			if (!XIMaskIsSetX(raw->valuators.mask, bit))
				continue;
			if (bit == 0) dx = raw->raw_values[index];
			else if (bit == 1) dy = raw->raw_values[index];
			++index;
		}
		if (dx != 0.0 || dy != 0.0)
			Events().OnPointerRelative(dx, dy);
	}
	XFreeEventData(m_dpy, &ev.xcookie);
}
