// x11_exchange_test.cpp - the clipboard and dropped files against a second program.
// The parent process holds the window under test, a forked child plays the other
// program on its own connection. Needs an X server; exit code 77 (skip) without one.
// It replaces the clipboard of the display it runs on: run it under Xvfb.
#include "../linux/x11_exchange.h"
#include "sys_window.h"

#include <X11/Xatom.h>
#include <X11/Xlib.h>

#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

void Linux_Log(int, const char* fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	std::vprintf(fmt, args);
	std::printf("\n");
	va_end(args);
}

namespace {

int g_failures = 0;
void Check(bool ok, const char* what)
{
	std::printf("%s: %s\n", ok ? "PASS" : "FAIL", what);
	std::fflush(stdout);
	if (!ok) ++g_failures;
}

const std::string kShort = "h\xC3\xA9llo \xE6\x97\xA5\xE6\x9C\xAC";
std::string LongText()
{
	std::string s;
	for (int i = 0; s.size() < 700000; ++i) s += "line " + std::to_string(i) + "\n";
	return s;
}
const char kUris[] = "# a comment\r\nfile:///tmp/a%20b%C3%A9.mp4\r\nhttp://example.org/x\r\nfile://localhost/tmp/c.srt\r\n";

// ------------------------------------------------------------------ the other program
struct Other {
	Display* d;
	Window w;
	Atom clipboard, utf8, incr, targets, uris, mine;
	explicit Other(Display* dpy) : d(dpy)
	{
		w = XCreateSimpleWindow(d, DefaultRootWindow(d), 0, 0, 10, 10, 0, 0, 0);
		XSelectInput(d, w, PropertyChangeMask);
		clipboard = XInternAtom(d, "CLIPBOARD", False);
		utf8 = XInternAtom(d, "UTF8_STRING", False);
		incr = XInternAtom(d, "INCR", False);
		targets = XInternAtom(d, "TARGETS", False);
		uris = XInternAtom(d, "text/uri-list", False);
		mine = XInternAtom(d, "OTHER_PROGRAM", False);
	}
	bool Next(int type, XEvent* ev, int ms = 3000)
	{
		const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
		while (std::chrono::steady_clock::now() < end) {
			if (XCheckTypedEvent(d, type, ev)) return true;
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
		return false;
	}
	void Reply(const XSelectionRequestEvent& ask, Atom property)
	{
		XEvent r{};
		r.xselection.type = SelectionNotify;
		r.xselection.requestor = ask.requestor;
		r.xselection.selection = ask.selection;
		r.xselection.target = ask.target;
		r.xselection.property = property;
		r.xselection.time = ask.time;
		XSendEvent(d, ask.requestor, False, 0, &r);
		XFlush(d);
	}
	// Owns a selection and answers one request: at once, in pieces, or not at all.
	bool Serve(Atom selection, const std::string& text, bool pieces, bool refuse = false)
	{
		XEvent ev;
		do {   // the request the silent step left unanswered is still queued
			if (!Next(SelectionRequest, &ev)) return false;
		} while (ev.xselectionrequest.selection != selection);
		const XSelectionRequestEvent ask = ev.xselectionrequest;
		if (refuse) { Reply(ask, None); return true; }
		if (!pieces) {
			XChangeProperty(d, ask.requestor, ask.property, ask.target, 8, PropModeReplace,
			                reinterpret_cast<const unsigned char*>(text.data()), static_cast<int>(text.size()));
			Reply(ask, ask.property);
			return true;
		}
		XSelectInput(d, ask.requestor, PropertyChangeMask);
		const long size = static_cast<long>(text.size());
		XChangeProperty(d, ask.requestor, ask.property, incr, 32, PropModeReplace, reinterpret_cast<const unsigned char*>(&size), 1);
		Reply(ask, ask.property);
		size_t at = 0;
		for (bool last = false; !last;) {
			do {
				if (!Next(PropertyNotify, &ev)) return false;
			} while (ev.xproperty.window != ask.requestor || ev.xproperty.atom != ask.property || ev.xproperty.state != PropertyDelete);
			const size_t n = std::min<size_t>(65536, text.size() - at);
			XChangeProperty(d, ask.requestor, ask.property, ask.target, 8, PropModeReplace,
			                reinterpret_cast<const unsigned char*>(text.data() + at), static_cast<int>(n));
			XFlush(d);
			at += n;
			last = n == 0;
		}
		return true;
	}
	std::string Paste(Atom target)
	{
		XConvertSelection(d, clipboard, target, mine, w, CurrentTime);
		XFlush(d);
		XEvent ev;
		if (!Next(SelectionNotify, &ev) || ev.xselection.property == None) return "(none)";
		Atom type;
		int format;
		unsigned long n, left;
		unsigned char* raw = nullptr;
		XGetWindowProperty(d, w, mine, 0, 1 << 22, True, AnyPropertyType, &type, &format, &n, &left, &raw);
		std::string s;
		if (raw && format == 8) s.assign(reinterpret_cast<char*>(raw), n);
		if (raw && format == 32)
			for (unsigned long i = 0; i < n; ++i)
				if (reinterpret_cast<unsigned long*>(raw)[i] == utf8) s = "offers text";
		if (raw) XFree(raw);
		return s;
	}
	void Drag(Window to, const char* message, long l1, long l2, long l3, long l4)
	{
		XEvent ev{};
		ev.xclient.type = ClientMessage;
		ev.xclient.window = to;
		ev.xclient.message_type = XInternAtom(d, message, False);
		ev.xclient.format = 32;
		ev.xclient.data.l[0] = static_cast<long>(w);
		ev.xclient.data.l[1] = l1; ev.xclient.data.l[2] = l2; ev.xclient.data.l[3] = l3; ev.xclient.data.l[4] = l4;
		XSendEvent(d, to, False, NoEventMask, &ev);
		XFlush(d);
	}
};

void Say(int fd, char c) { if (write(fd, &c, 1) != 1) _exit(3); }
char Hear(int fd) { char c = 0; return read(fd, &c, 1) == 1 ? c : 0; }

// The child: does the step it is told, answers '1' (fine) or '0'.
int RunOther(int in, int out)
{
	Display* d = XOpenDisplay(nullptr);
	if (!d) return 2;
	Other o(d);
	Window target = 0;
	if (read(in, &target, sizeof(target)) != static_cast<ssize_t>(sizeof(target))) return 2;
	const std::string longText = LongText();
	for (char step; (step = Hear(in)) != 0;) {
		bool ok = true;
		if (step == 's' || step == 'l' || step == 'r') {   // short, long in pieces, refuse
			XSetSelectionOwner(d, o.clipboard, o.w, CurrentTime);
			XSync(d, False);
			Say(out, 'g');   // go: the parent asks now
			ok = o.Serve(o.clipboard, step == 'l' ? longText : kShort, step == 'l', step == 'r');
		} else if (step == 'm') {   // owns it and never answers
			XSetSelectionOwner(d, o.clipboard, o.w, CurrentTime);
			XSync(d, False);
		} else if (step == 'p') {
			ok = o.Paste(o.targets) == "offers text" && o.Paste(o.utf8) == longText;
		} else if (step == 'd' || step == 'w') {   // a drag of files, or of something else
			const Atom selection = XInternAtom(d, "XdndSelection", False), copy = XInternAtom(d, "XdndActionCopy", False);
			XSetSelectionOwner(d, selection, o.w, CurrentTime);
			Atom type; int format; unsigned long n = 0, left; unsigned char* raw = nullptr;
			XGetWindowProperty(d, target, XInternAtom(d, "XdndAware", False), 0, 1, False, XA_ATOM, &type, &format, &n, &left, &raw);
			ok = n == 1 && raw && *reinterpret_cast<unsigned long*>(raw) == 5;
			o.Drag(target, "XdndEnter", 5L << 24, static_cast<long>(step == 'd' ? o.uris : o.utf8), 0, 0);
			o.Drag(target, "XdndPosition", 0, (130L << 16) | 90, CurrentTime, static_cast<long>(copy));
			XEvent ev;
			ok = ok && o.Next(ClientMessage, &ev) && (ev.xclient.data.l[1] & 1) == (step == 'd' ? 1 : 0);
			o.Drag(target, "XdndDrop", 0, CurrentTime, 0, 0);
			if (step == 'd') ok = ok && o.Serve(selection, kUris, false);
			ok = ok && o.Next(ClientMessage, &ev) && ev.xclient.message_type == XInternAtom(d, "XdndFinished", False) &&
			     (ev.xclient.data.l[1] & 1) == (step == 'd' ? 1 : 0);
		}
		Say(out, ok ? '1' : '0');
	}
	XCloseDisplay(d);
	return 0;
}

} // namespace

int main()
{
	// No X server needed for this one.
	const std::vector<std::string> parsed = X11Exchange::PathsFromUriList(std::string(kUris) + "file:///bad%zz\r\nfile:///cut%00off\r\nfile:///end%4");
	Check(parsed.size() == 2 && parsed[0] == "/tmp/a b\xC3\xA9.mp4" && parsed[1] == "/tmp/c.srt", "a list of dropped files is read, what is not a local file is left out");

	int toChild[2], fromChild[2];
	if (pipe(toChild) || pipe(fromChild)) return 2;
	const pid_t pid = fork();   // before any X connection exists
	if (pid == 0) {
		close(toChild[1]);
		close(fromChild[0]);
		_exit(RunOther(toChild[0], fromChild[1]));
	}
	close(toChild[0]);
	close(fromChild[1]);

	Display* d = XOpenDisplay(nullptr);
	if (!d) {
		std::printf("SKIP: no X server\n");
		return g_failures ? 1 : 77;
	}
	const Window win = XCreateSimpleWindow(d, DefaultRootWindow(d), 100, 50, 300, 200, 0, 0, 0);
	XSelectInput(d, win, PropertyChangeMask | StructureNotifyMask);
	XMapWindow(d, win);
	XSync(d, False);
	std::vector<std::string> dropped;
	int dropX = -1, dropY = -1;
	X11Exchange exchange;
	exchange.Attach(d, win, DefaultRootWindow(d), [&](const std::vector<std::string>& paths, int x, int y) { dropped = paths; dropX = x; dropY = y; });
	XSync(d, False);
	if (write(toChild[1], &win, sizeof(win)) != static_cast<ssize_t>(sizeof(win))) return 2;

	const auto pump = [&](int ms) {
		const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
		while (std::chrono::steady_clock::now() < end) {
			while (XPending(d)) { XEvent ev; XNextEvent(d, &ev); exchange.HandleEvent(ev); }
			std::this_thread::sleep_for(std::chrono::milliseconds(1));
		}
	};
	const auto ask = [&](char step) {   // a step of the child while this side pumps, as a program does
		Say(toChild[1], step);
		char answer = 0;
		std::thread wait([&] { answer = Hear(fromChild[0]); });
		const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(8);
		while (!answer && std::chrono::steady_clock::now() < end) pump(2);
		wait.join();
		return answer == '1';
	};

	std::string text;
	Say(toChild[1], 's'); Hear(fromChild[0]);
	bool got = exchange.GetText(text);
	Check(got && text == kShort && Hear(fromChild[0]) == '1', "a text another program copied is pasted");
	Say(toChild[1], 'l'); Hear(fromChild[0]);
	got = exchange.GetText(text);
	Check(got && text == LongText() && Hear(fromChild[0]) == '1', "a long one too, which comes in pieces");
	Say(toChild[1], 'r'); Hear(fromChild[0]);
	got = exchange.GetText(text);
	Check(!got && text.empty() && Hear(fromChild[0]) == '1', "something that is not text gives nothing");
	Check(ask('m'), "a program that never answers takes the clipboard");
	const auto start = std::chrono::steady_clock::now();
	got = exchange.GetText(text);
	const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
	Check(!got && waited >= 400 && waited < 1500, "and is waited for half a second, not for ever");

	Check(exchange.SetText(LongText()) && exchange.GetText(text) && text == LongText(), "this program's own copy comes back");
	Check(ask('p'), "another program can paste it");

	Check(ask('d'), "a drag of files is accepted and finished");
	Check(dropped.size() == 2 && dropped[0] == "/tmp/a b\xC3\xA9.mp4" && dropped[1] == "/tmp/c.srt", "the dropped files arrive");
	Window root;
	int ox = 0, oy = 0;
	XTranslateCoordinates(d, DefaultRootWindow(d), win, 130, 90, &ox, &oy, &root);
	Check(dropX == ox && dropY == oy, "with the place they were dropped at");
	dropped.clear();
	Check(ask('w') && dropped.empty(), "a drag of something else is turned down");

	// The other program's window is gone when the answer is sent: this must not end us.
	XEvent ghost{};
	ghost.xselectionrequest.type = SelectionRequest;
	ghost.xselectionrequest.display = d;
	ghost.xselectionrequest.owner = win;
	ghost.xselectionrequest.requestor = 0x7ABCDE;
	ghost.xselectionrequest.selection = XInternAtom(d, "CLIPBOARD", False);
	ghost.xselectionrequest.target = XInternAtom(d, "UTF8_STRING", False);
	ghost.xselectionrequest.property = ghost.xselectionrequest.target;
	exchange.SetText("x");
	exchange.HandleEvent(ghost);
	pump(50);
	Check(true, "a program that vanished while pasting does not end this one");

	close(toChild[1]);
	int status = 0;
	waitpid(pid, &status, 0);
	exchange.Shutdown();
	XCloseDisplay(d);
	std::printf("%d failure(s)\n", g_failures);
	return g_failures ? 1 : 0;
}
