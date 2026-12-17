#pragma once
// ===========================================================================
// x11_exchange.h - text and files exchanged with other X11 programs: the
// clipboard (the CLIPBOARD selection) and files dropped on the window (XDND 5).
//
// X11 has no clipboard store. The program that copied keeps the text and hands
// it out when another one asks, so copied text is gone once its program ends
// (unless the desktop runs a clipboard manager).
//
// PRIVATE to the Linux backend. NO Xlib IN THIS HEADER (see x11_window.h).
// ===========================================================================
#include <functional>
#include <string>
#include <vector>

struct _XDisplay;
union _XEvent;

class X11Exchange {
public:
	using DropCallback = std::function<void(const std::vector<std::string>& paths, int x, int y)>;

	// The window exists and selects PropertyChangeMask. Says on it that files may
	// be dropped there.
	void Attach(_XDisplay* dpy, unsigned long win, unsigned long root, DropCallback onDrop);
	void Shutdown();

	// Every event of the window. True: it was for this unit.
	bool HandleEvent(const _XEvent& ev);

	bool SetText(const std::string& utf8);
	// Asks the owner and waits for its answer, half a second at most.
	bool GetText(std::string& utf8);

	// The local files of a text/uri-list (RFC 2483), as UTF-8 paths. Public for tests.
	static std::vector<std::string> PathsFromUriList(const std::string& list);

private:
	void AnswerRequest(const _XEvent& ev);
	bool ReadProperty(unsigned long property, unsigned long* type, std::string& data);
	void SendDrag(unsigned long to, unsigned long message, long l1, long l2, long l3, long l4);
	void EndDrag(bool taken);

	_XDisplay*    m_dpy = nullptr;
	unsigned long m_win = 0;
	unsigned long m_root = 0;
	DropCallback  m_onDrop;

	std::string   m_text;            // what this program copied
	bool          m_owner = false;   // and it is still the newest copy

	unsigned long m_dragSource = 0;  // the window a drag comes from, 0 = none over us
	bool          m_dragFiles = false;
	int           m_dragX = 0, m_dragY = 0;

	struct Atoms {
		unsigned long clipboard = 0, targets = 0, utf8 = 0, textPlain = 0, incr = 0, transfer = 0;
		unsigned long uriList = 0, aware = 0, enter = 0, position = 0, status = 0, leave = 0, drop = 0,
		              finished = 0, selection = 0, typeList = 0, copy = 0, dropData = 0;
	} m_atoms;
};
