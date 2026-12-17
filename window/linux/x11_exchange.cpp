// ===========================================================================
// x11_exchange.cpp - see x11_exchange.h.
// ===========================================================================
#include "x11_exchange.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>

#include <poll.h>

#include <algorithm>
#include <chrono>
#include <cstring>

#include "linux_log.h"

namespace {

constexpr int kDragVersion = 5;
constexpr size_t kMaxText = 8u * 1024u * 1024u;   // as the Wayland library's limit

// The other program's window can be gone by the time we write to it, and Xlib's
// default answer to that error is to end THIS program. Requests to foreign windows
// run inside this guard.
class ForeignWindow {
public:
	explicit ForeignWindow(Display* dpy) : m_dpy(dpy)
	{
		XSync(m_dpy, False);   // errors of earlier requests still reach the usual handler
		m_previous = XSetErrorHandler(&Ignore);
	}
	~ForeignWindow()
	{
		XSync(m_dpy, False);
		XSetErrorHandler(m_previous);
	}
	ForeignWindow(const ForeignWindow&) = delete;
	ForeignWindow& operator=(const ForeignWindow&) = delete;

private:
	static int Ignore(Display*, XErrorEvent*) { return 0; }
	Display* m_dpy;
	int (*m_previous)(Display*, XErrorEvent*) = nullptr;
};

struct Wanted {
	Window win;
	int type;
	Atom atom;      // of the selection, or of the property
};

Bool IsWanted(Display*, XEvent* ev, XPointer arg)
{
	const Wanted& w = *reinterpret_cast<const Wanted*>(arg);
	if (ev->type != w.type)
		return False;
	if (w.type == SelectionNotify)
		return ev->xselection.requestor == w.win && ev->xselection.selection == w.atom;
	return ev->xproperty.window == w.win && ev->xproperty.atom == w.atom && ev->xproperty.state == PropertyNewValue;
}

// Takes one such event out of the queue, waiting for it until the deadline. Every
// other event stays queued for the normal pump.
bool WaitFor(Display* dpy, const Wanted& wanted, std::chrono::steady_clock::time_point deadline, XEvent* out)
{
	for (;;) {
		if (XCheckIfEvent(dpy, out, &IsWanted, reinterpret_cast<XPointer>(const_cast<Wanted*>(&wanted))))
			return true;
		const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
		if (left <= 0)
			return false;
		pollfd fd{ ConnectionNumber(dpy), POLLIN, 0 };
		poll(&fd, 1, static_cast<int>(std::min<long long>(left, 20)));
	}
}

int HexValue(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

} // namespace

void X11Exchange::Attach(_XDisplay* dpy, unsigned long win, unsigned long root, DropCallback onDrop)
{
	m_dpy = dpy;
	m_win = win;
	m_root = root;
	m_onDrop = std::move(onDrop);
	const auto atom = [dpy](const char* name) { return XInternAtom(dpy, name, False); };
	m_atoms.clipboard = atom("CLIPBOARD");
	m_atoms.targets = atom("TARGETS");
	m_atoms.utf8 = atom("UTF8_STRING");
	m_atoms.textPlain = atom("text/plain;charset=utf-8");
	m_atoms.incr = atom("INCR");
	m_atoms.transfer = atom("SHARED_WINDOW_CLIPBOARD");
	m_atoms.uriList = atom("text/uri-list");
	m_atoms.aware = atom("XdndAware");
	m_atoms.enter = atom("XdndEnter");
	m_atoms.position = atom("XdndPosition");
	m_atoms.status = atom("XdndStatus");
	m_atoms.leave = atom("XdndLeave");
	m_atoms.drop = atom("XdndDrop");
	m_atoms.finished = atom("XdndFinished");
	m_atoms.selection = atom("XdndSelection");
	m_atoms.typeList = atom("XdndTypeList");
	m_atoms.copy = atom("XdndActionCopy");
	m_atoms.dropData = atom("SHARED_WINDOW_DROP");

	const unsigned long version = kDragVersion;   // format 32 is an array of long in Xlib
	XChangeProperty(m_dpy, m_win, m_atoms.aware, XA_ATOM, 32, PropModeReplace,
	                reinterpret_cast<const unsigned char*>(&version), 1);
}

void X11Exchange::Shutdown()
{
	// Ownership ends with the window; nothing has to be given back.
	m_dpy = nullptr;
	m_win = 0;
	m_owner = false;
	m_text.clear();
	m_dragSource = 0;
	m_onDrop = nullptr;
}

// ---------------------------------------------------------------------------
// Clipboard
// ---------------------------------------------------------------------------
bool X11Exchange::SetText(const std::string& utf8)
{
	if (!m_dpy || utf8.size() > kMaxText)
		return false;
	m_text = utf8;
	XSetSelectionOwner(m_dpy, m_atoms.clipboard, m_win, CurrentTime);
	m_owner = XGetSelectionOwner(m_dpy, m_atoms.clipboard) == m_win;
	if (!m_owner)
		WLOG_WARN("LinuxWindow: another program kept the clipboard; the copy was not made");
	return m_owner;
}

bool X11Exchange::ReadProperty(unsigned long property, unsigned long* type, std::string& data)
{
	Atom actual = None;
	int format = 0;
	unsigned long items = 0, left = 0;
	unsigned char* raw = nullptr;
	const long words = static_cast<long>(kMaxText / 4);
	if (XGetWindowProperty(m_dpy, m_win, property, 0, words, True, AnyPropertyType, &actual, &format, &items, &left, &raw) != Success)
		return false;
	if (type)
		*type = actual;
	data.clear();
	if (raw && format == 8)
		data.assign(reinterpret_cast<const char*>(raw), items);
	if (raw)
		XFree(raw);
	return actual != None;
}

bool X11Exchange::GetText(std::string& utf8)
{
	utf8.clear();
	if (!m_dpy)
		return false;
	const Window owner = XGetSelectionOwner(m_dpy, m_atoms.clipboard);
	if (owner == None)
		return false;
	if (owner == m_win) {
		utf8 = m_text;
		return true;
	}

	const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
	XDeleteProperty(m_dpy, m_win, m_atoms.transfer);
	XConvertSelection(m_dpy, m_atoms.clipboard, m_atoms.utf8, m_atoms.transfer, m_win, CurrentTime);
	XFlush(m_dpy);
	XEvent ev;
	if (!WaitFor(m_dpy, { m_win, SelectionNotify, m_atoms.clipboard }, deadline, &ev)) {
		WLOG_WARN("LinuxWindow: the program that holds the clipboard did not answer");
		return false;
	}
	if (ev.xselection.property == None)
		return false;   // it holds something that is not text

	// The answer has put the property there, so its PropertyNotify is already queued. An
	// INCR transfer counts those events: take this one out before the first piece.
	XEvent first;
	WaitFor(m_dpy, { m_win, PropertyNotify, m_atoms.transfer }, std::chrono::steady_clock::now(), &first);
	unsigned long type = 0;
	if (!ReadProperty(m_atoms.transfer, &type, utf8))   // reading deletes it, which asks for the first piece
		return false;
	if (type != m_atoms.incr)
		return true;

	// A long text comes in pieces, each a new value of the property; an empty one ends it.
	utf8.clear();
	XFlush(m_dpy);
	for (;;) {
		const auto patience = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
		std::string piece;
		if (!WaitFor(m_dpy, { m_win, PropertyNotify, m_atoms.transfer }, patience, &ev) ||
		    !ReadProperty(m_atoms.transfer, nullptr, piece) || utf8.size() + piece.size() > kMaxText) {
			WLOG_WARN("LinuxWindow: a long clipboard text stopped halfway");
			utf8.clear();
			return false;
		}
		XFlush(m_dpy);
		if (piece.empty())
			return true;
		utf8 += piece;
	}
}

// Another program pastes what this one copied.
void X11Exchange::AnswerRequest(const XEvent& ev)
{
	const XSelectionRequestEvent& ask = ev.xselectionrequest;
	XEvent reply;
	std::memset(&reply, 0, sizeof(reply));
	reply.xselection.type = SelectionNotify;
	reply.xselection.display = m_dpy;
	reply.xselection.requestor = ask.requestor;
	reply.xselection.selection = ask.selection;
	reply.xselection.target = ask.target;
	reply.xselection.time = ask.time;
	reply.xselection.property = None;

	const Atom property = ask.property != None ? ask.property : ask.target;   // an old client names none
	const ForeignWindow guard(m_dpy);
	if (m_owner && ask.selection == m_atoms.clipboard) {
		if (ask.target == m_atoms.targets) {
			const unsigned long offered[] = { m_atoms.targets, m_atoms.utf8, m_atoms.textPlain };
			XChangeProperty(m_dpy, ask.requestor, property, XA_ATOM, 32, PropModeReplace,
			                reinterpret_cast<const unsigned char*>(offered), 3);
			reply.xselection.property = property;
		} else if (ask.target == m_atoms.utf8 || ask.target == m_atoms.textPlain) {
			long limit = XExtendedMaxRequestSize(m_dpy);
			if (limit <= 0)
				limit = XMaxRequestSize(m_dpy);
			if (m_text.size() + 256 < static_cast<size_t>(limit) * 4) {
				XChangeProperty(m_dpy, ask.requestor, property, ask.target, 8, PropModeReplace,
				                reinterpret_cast<const unsigned char*>(m_text.data()), static_cast<int>(m_text.size()));
				reply.xselection.property = property;
			} else {
				WLOG_WARN("LinuxWindow: the copied text is too long for this X server to hand over in one piece");
			}
		}
	}
	XSendEvent(m_dpy, ask.requestor, False, 0, &reply);
}

// ---------------------------------------------------------------------------
// Files dropped on the window
// ---------------------------------------------------------------------------
std::vector<std::string> X11Exchange::PathsFromUriList(const std::string& list)
{
	std::vector<std::string> paths;
	for (size_t at = 0; at < list.size();) {
		size_t end = list.find_first_of("\r\n", at);
		if (end == std::string::npos)
			end = list.size();
		const std::string line = list.substr(at, end - at);
		at = end + 1;
		static const char kFile[] = "file://";
		if (line.compare(0, sizeof(kFile) - 1, kFile) != 0)
			continue;   // a comment, an empty line, a web address
		// file:///path, or file://host/path: the host is this machine, or the path is no use.
		const size_t slash = line.find('/', sizeof(kFile) - 1);
		if (slash == std::string::npos)
			continue;
		std::string path;
		bool valid = true;
		for (size_t i = slash; i < line.size() && valid; ++i) {
			if (line[i] != '%') {
				path += line[i];
				continue;
			}
			const int high = i + 1 < line.size() ? HexValue(line[i + 1]) : -1;
			const int low = i + 2 < line.size() ? HexValue(line[i + 2]) : -1;
			valid = high >= 0 && low >= 0 && (high || low);   // %00 would cut the path short
			if (valid)
				path += static_cast<char>(high * 16 + low);
			i += 2;
		}
		if (valid)
			paths.push_back(std::move(path));
	}
	return paths;
}

void X11Exchange::SendDrag(unsigned long to, unsigned long message, long l1, long l2, long l3, long l4)
{
	XEvent ev;
	std::memset(&ev, 0, sizeof(ev));
	ev.xclient.type = ClientMessage;
	ev.xclient.display = m_dpy;
	ev.xclient.window = to;
	ev.xclient.message_type = message;
	ev.xclient.format = 32;
	ev.xclient.data.l[0] = static_cast<long>(m_win);
	ev.xclient.data.l[1] = l1;
	ev.xclient.data.l[2] = l2;
	ev.xclient.data.l[3] = l3;
	ev.xclient.data.l[4] = l4;
	const ForeignWindow guard(m_dpy);
	XSendEvent(m_dpy, to, False, NoEventMask, &ev);
}

void X11Exchange::EndDrag(bool taken)
{
	if (m_dragSource)
		SendDrag(m_dragSource, m_atoms.finished, taken ? 1 : 0, taken ? static_cast<long>(m_atoms.copy) : 0, 0, 0);
	m_dragSource = 0;
	m_dragFiles = false;
}

bool X11Exchange::HandleEvent(const XEvent& ev)
{
	if (!m_dpy)
		return false;

	if (ev.type == SelectionRequest) {
		AnswerRequest(ev);
		return true;
	}
	if (ev.type == SelectionClear) {
		if (ev.xselectionclear.selection == m_atoms.clipboard) {
			m_owner = false;
			m_text.clear();
		}
		return true;
	}
	if (ev.type == SelectionNotify) {
		// The files of a drop. (GetText takes its own answer out of the queue itself.)
		if (ev.xselection.selection == m_atoms.selection && m_dragSource) {
			std::string list;
			const bool ok = ev.xselection.property != None && ReadProperty(ev.xselection.property, nullptr, list);
			const std::vector<std::string> paths = ok ? PathsFromUriList(list) : std::vector<std::string>();
			const int x = m_dragX, y = m_dragY;
			EndDrag(!paths.empty());   // the other program waits for this: before the callback
			if (!paths.empty() && m_onDrop)
				m_onDrop(paths, x, y);
		}
		return true;
	}
	if (ev.type != ClientMessage || ev.xclient.format != 32)
		return false;

	const Atom message = ev.xclient.message_type;
	const long* l = ev.xclient.data.l;
	const unsigned long source = static_cast<unsigned long>(l[0]);
	if (message == m_atoms.enter) {
		m_dragSource = source;
		m_dragFiles = false;
		if (l[1] & 1) {   // more than three types: they are in a property of the source
			Atom actual = None;
			int format = 0;
			unsigned long items = 0, left = 0;
			unsigned char* raw = nullptr;
			const ForeignWindow guard(m_dpy);
			if (XGetWindowProperty(m_dpy, source, m_atoms.typeList, 0, 1024, False, XA_ATOM, &actual, &format, &items,
			                       &left, &raw) == Success && raw) {
				const unsigned long* types = reinterpret_cast<const unsigned long*>(raw);
				for (unsigned long i = 0; format == 32 && i < items; ++i)
					m_dragFiles = m_dragFiles || types[i] == m_atoms.uriList;
			}
			if (raw)
				XFree(raw);
		} else {
			for (int i = 2; i <= 4; ++i)
				m_dragFiles = m_dragFiles || static_cast<unsigned long>(l[i]) == m_atoms.uriList;
		}
		return true;
	}
	if (message == m_atoms.position) {
		if (source != m_dragSource)
			return true;
		const int rootX = static_cast<int>((l[2] >> 16) & 0xFFFF), rootY = static_cast<int>(l[2] & 0xFFFF);
		Window child = 0;
		XTranslateCoordinates(m_dpy, m_root, m_win, rootX, rootY, &m_dragX, &m_dragY, &child);
		SendDrag(source, m_atoms.status, m_dragFiles ? 1 : 0, 0, 0, m_dragFiles ? static_cast<long>(m_atoms.copy) : 0);
		return true;
	}
	if (message == m_atoms.leave) {
		if (source == m_dragSource)
			m_dragSource = 0;
		return true;
	}
	if (message == m_atoms.drop) {
		if (source != m_dragSource)
			return true;
		if (!m_dragFiles) {
			EndDrag(false);
			return true;
		}
		XConvertSelection(m_dpy, m_atoms.selection, m_atoms.uriList, m_atoms.dropData, m_win, static_cast<Time>(l[2]));
		return true;   // the answer comes as a SelectionNotify
	}
	return false;
}
