// ===========================================================================
// x11_text.cpp - see x11_text.h.
// ===========================================================================
#include "x11_text.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#include <clocale>
#include <cstring>

#include "linux_keys.h"
#include "linux_log.h"

bool X11Text::Init(_XDisplay* dpy, unsigned long win)
{
	Shutdown();
	m_dpy = dpy;

	// The locale first: see the header. A program that called setlocale itself
	// (anything but "C"/"POSIX") keeps what it chose.
	const char* before = std::setlocale(LC_CTYPE, nullptr);
	const bool programChose = before && std::strcmp(before, "C") != 0 && std::strcmp(before, "POSIX") != 0;
	if (!programChose)
		std::setlocale(LC_CTYPE, "");
	const char* now = std::setlocale(LC_CTYPE, nullptr);
	const char* localeName = now ? now : "?";
	const char* how = programChose ? "chosen by the program" : "set by the window module from the environment";

	if (!XSupportsLocale()) {
		WLOG_INFO("LinuxWindow: text input: locale \"%s\" (%s) is not supported by Xlib; Latin-1 key lookup only",
		          localeName, how);
		return false;
	}
	XSetLocaleModifiers("");

	XIM im = XOpenIM(dpy, nullptr, nullptr, nullptr);
	if (!im) {
		WLOG_INFO("LinuxWindow: text input: locale \"%s\" (%s), no input method could be opened; Latin-1 key lookup only",
		          localeName, how);
		return false;
	}
	XIC ic = XCreateIC(im, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
	                   XNClientWindow, static_cast<Window>(win), XNFocusWindow, static_cast<Window>(win), nullptr);
	if (!ic) {
		WLOG_INFO("LinuxWindow: text input: locale \"%s\" (%s), the input method has no preedit-nothing/status-nothing "
		          "style; Latin-1 key lookup only", localeName, how);
		XCloseIM(im);
		return false;
	}
	m_im = im;
	m_ic = ic;
	WLOG_INFO("LinuxWindow: text input: locale \"%s\" (%s), input method open (Xutf8LookupString)", localeName, how);
	return true;
}

bool X11Text::Filter(void* xevent)
{
	if (!m_dpy || !xevent)
		return false;
	return XFilterEvent(static_cast<XEvent*>(xevent), None) != False;
}

void X11Text::FocusGained()
{
	if (m_ic)
		XSetICFocus(static_cast<XIC>(m_ic));
}

void X11Text::FocusLost()
{
	if (m_ic)
		XUnsetICFocus(static_cast<XIC>(m_ic));
}

int X11Text::Lookup(void* xkeyEvent, uint32_t* utf16, int max, unsigned long* outSym)
{
	if (outSym)
		*outSym = 0;
	if (!m_dpy || !xkeyEvent || !utf16 || max <= 0)
		return 0;
	XKeyEvent* ke = static_cast<XKeyEvent*>(xkeyEvent);

	char buf[128];
	KeySym sym = NoSymbol;
	int n = 0;
	if (m_ic) {
		Status status = 0;
		n = Xutf8LookupString(static_cast<XIC>(m_ic), ke, buf, static_cast<int>(sizeof(buf)) - 1, &sym, &status);
		if (status == XBufferOverflow || (status != XLookupChars && status != XLookupBoth))
			n = 0;
		if (status != XLookupKeySym && status != XLookupBoth)
			sym = NoSymbol;
	} else {
		// Latin-1: widen each byte to UTF-8 so one conversion path serves both.
		char raw[64];
		n = XLookupString(ke, raw, static_cast<int>(sizeof(raw)) - 1, &sym, nullptr);
		int o = 0;
		for (int i = 0; i < n && o + 2 < static_cast<int>(sizeof(buf)); ++i) {
			const unsigned char c = static_cast<unsigned char>(raw[i]);
			if (c < 0x80) {
				buf[o++] = static_cast<char>(c);
			} else {
				buf[o++] = static_cast<char>(0xC0 | (c >> 6));
				buf[o++] = static_cast<char>(0x80 | (c & 0x3F));
			}
		}
		n = o;
	}
	if (outSym)
		*outSym = static_cast<unsigned long>(sym);
	if (n <= 0)
		return 0;
	buf[n] = 0;
	return Utf8ToUtf16Units(buf, utf16, max);
}

void X11Text::Shutdown()
{
	if (m_ic)
		XDestroyIC(static_cast<XIC>(m_ic));
	if (m_im)
		XCloseIM(static_cast<XIM>(m_im));
	m_ic = nullptr;
	m_im = nullptr;
	m_dpy = nullptr;
}
