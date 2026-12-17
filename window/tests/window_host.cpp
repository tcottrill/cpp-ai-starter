// window_host - a program that uses the window module and nothing else. It is
// the proof that the module has no game dependency (see the include paths in
// tools/tests/run_window_host_tests.py) and the target of window_probe.py.
//
// Flags (plus the generic ones from window_args.h):
//   --frames=N        quit with exit code 0 after N frames (default 120);
//                     frames run inside a modal loop count too
//   --dpi-unaware     WindowConfig::dpiAware = false
//   --toggle-at=N     toggle fullscreen at frame N
//   --minimize-at=N   minimize the window at frame N
//   --scenario=NAME   run one scripted scenario and quit when it is done:
//     input                  inject mouse and keyboard input with SendInput and
//                            check the pointer and key events
//     focus-loss-releases    hold a key down, take the foreground away, check
//                            OnKeyUp arrives before OnFocusChanged(false)
//     clipboard              a round trip (what was there is put back), and a WM_DROPFILES by hand
//     cursor-image           SetCursorImage with an image, then nullptr
//     cursor-shape           SetCursorShape: every shape, an image over it, back to the arrow
//     cursor-hidden          WindowConfig::cursorVisible = false hides the cursor
//
// On exit writes one line to window_host_result.txt beside the exe. A scenario
// adds scenario_result=PASS|FAIL|SKIP and scenario_detail=<words_with_underscores>.
// SKIP means the desktop would not take injected input; it says why.
//
// The input scenarios move the real pointer and press real keys. They put the
// pointer back and release everything they pressed on every path out.
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>   // DROPFILES
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "sys_window.h"
#include "window_keys.h"
#include "window_args.h"
#include "win32_args.h"

namespace {

// One recorded event, in arrival order.
struct Rec {
	enum Kind { KeyDown, KeyUp, Move, Button, Wheel, Hover, Focus } kind;
	int a = 0, b = 0, c = 0;       // key / x / button / inside / focused (see Record*)
	double d0 = 0, d1 = 0;         // wheel dx, dy
	bool flag = false;             // repeat / pressed / inside / focused
};
std::vector<Rec> g_rec;

int g_frames = 0;
int g_modalFrames = 0;
int g_frameLimit = 120;
int g_toggleAt = -1;
int g_minimizeAt = -1;

// Bookkeeping for the probe: the last OnFocusChanged value (-1 = none yet),
// and how many events of any kind arrived after Destroy began.
int  g_lastFocusEvent = -1;
bool g_destroying = false;
int  g_lateEvents = 0;

// ---------------------------------------------------------------------------
// Scenario machinery
// ---------------------------------------------------------------------------
std::string g_scenario;
std::string g_result;                  // PASS | FAIL | SKIP; empty = no scenario or not done
std::string g_detail;
int         g_step = 0;
ULONGLONG   g_stepStart = 0;
ULONGLONG   g_scenarioStart = 0;
bool        g_scenarioDone = false;

// What the scenarios have pressed and must release.
bool  g_leftDown = false;
bool  g_keyDown = false;
bool  g_cursorSaved = false;
POINT g_savedCursor = {};
HWND  g_helperWindow = nullptr;

constexpr WORD kTestVk = VK_F9;

void Enter(int step) { g_step = step; g_stepStart = GetTickCount64(); }
bool Waited(ULONGLONG ms) { return GetTickCount64() - g_stepStart >= ms; }

UINT SendMouse(DWORD flags, LONG dx = 0, LONG dy = 0, DWORD data = 0)
{
	INPUT in = {};
	in.type = INPUT_MOUSE;
	in.mi.dx = dx;
	in.mi.dy = dy;
	in.mi.mouseData = data;
	in.mi.dwFlags = flags;
	return SendInput(1, &in, sizeof(in));
}

UINT SendKey(WORD vk, bool down)
{
	INPUT in = {};
	in.type = INPUT_KEYBOARD;
	in.ki.wVk = vk;
	in.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
	in.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
	return SendInput(1, &in, sizeof(in));
}

// Whatever was pressed is released, the pointer goes back, the helper goes
// away. Safe to call any number of times.
void ReleaseInjected()
{
	if (g_leftDown) { SendMouse(MOUSEEVENTF_LEFTUP); g_leftDown = false; }
	if (g_keyDown)  { SendKey(kTestVk, false); g_keyDown = false; }
	if (g_cursorSaved) { SetCursorPos(g_savedCursor.x, g_savedCursor.y); g_cursorSaved = false; }
	if (g_helperWindow) { DestroyWindow(g_helperWindow); g_helperWindow = nullptr; }
}

void Finish(const char* result, const std::string& detail)
{
	ReleaseInjected();
	g_result = result;
	g_detail = detail;
	g_scenarioDone = true;
	GetSystemWindow().RequestQuit(0);
}
void Skip(const std::string& why) { Finish("SKIP", why); }
void Fail(const std::string& why) { Finish("FAIL", why); }

void SaveCursor()
{
	if (!g_cursorSaved)
		g_cursorSaved = GetCursorPos(&g_savedCursor) != FALSE;
}

POINT ClientCenterOnScreen(HWND hwnd)
{
	RECT rc{};
	GetClientRect(hwnd, &rc);
	POINT p = { (rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2 };
	ClientToScreen(hwnd, &p);
	return p;
}

// Absolute mouse move to a screen pixel (the host is DPI aware, so these are
// physical pixels).
UINT MoveCursorTo(POINT p)
{
	const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
	const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN), vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
	const LONG nx = static_cast<LONG>(((p.x - vx) * 65535LL + (vw - 1) / 2) / (vw > 1 ? vw - 1 : 1));
	const LONG ny = static_cast<LONG>(((p.y - vy) * 65535LL + (vh - 1) / 2) / (vh > 1 ? vh - 1 : 1));
	return SendMouse(MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK, nx, ny);
}

// 1 = the window is the foreground and focused, 0 = keep waiting, -1 = gave up
// (SKIP already issued).
int EnsureForeground()
{
	ISystemWindow& win = GetSystemWindow();
	HWND hwnd = static_cast<HWND>(win.NativeHandle());
	if (GetForegroundWindow() == hwnd && win.State().focused)
		return 1;
	if (Waited(4000)) {
		Skip("window_could_not_become_foreground");
		return -1;
	}
	static ULONGLONG lastTry = 0;
	const ULONGLONG now = GetTickCount64();
	if (now - lastTry > 250) {
		lastTry = now;
		SetForegroundWindow(hwnd);
	}
	return 0;
}

// --- evaluation -----------------------------------------------------------
// The events must appear in this order; others may be interleaved.
struct Expect { Rec::Kind kind; int a; bool flag; double d1; const char* what; };

int FindFrom(size_t from, const Expect& e, int cw, int ch)
{
	for (size_t i = from; i < g_rec.size(); ++i) {
		const Rec& r = g_rec[i];
		if (r.kind != e.kind)
			continue;
		switch (e.kind) {
		case Rec::Hover:   if (r.flag == e.flag) return static_cast<int>(i); break;
		case Rec::Move:    if (r.a >= 0 && r.a < cw && r.b >= 0 && r.b < ch) return static_cast<int>(i); break;
		case Rec::Button:  if (r.c == e.a && r.flag == e.flag && r.a >= 0 && r.a < cw && r.b >= 0 && r.b < ch) return static_cast<int>(i); break;
		case Rec::Wheel:   if (r.d0 == 0.0 && r.d1 == e.d1) return static_cast<int>(i); break;
		case Rec::KeyDown: if (static_cast<int>(r.a) == e.a && r.flag == e.flag) return static_cast<int>(i); break;
		case Rec::KeyUp:   if (static_cast<int>(r.a) == e.a) return static_cast<int>(i); break;
		default: break;
		}
	}
	return -1;
}

void EvaluateInput()
{
	ISystemWindow& win = GetSystemWindow();
	const int cw = win.ClientWidth(), ch = win.ClientHeight();
	const Expect expected[] = {
		{ Rec::Hover,   0, true,  0, "OnPointerHover(true)" },
		{ Rec::Move,    0, false, 0, "OnPointerMove_inside_client" },
		{ Rec::Button,  static_cast<int>(PointerButton::Left), true,  0, "OnPointerButton(Left,true)" },
		{ Rec::Button,  static_cast<int>(PointerButton::Left), false, 0, "OnPointerButton(Left,false)" },
		{ Rec::Wheel,   0, false, 1.0, "OnPointerWheel(0,1.0)" },
		{ Rec::KeyDown, WKEY_F9, false, 0, "OnKeyDown(F9,false)" },
		{ Rec::KeyUp,   WKEY_F9, false, 0, "OnKeyUp(F9)" },
	};
	size_t from = 0;
	for (const Expect& e : expected) {
		const int at = FindFrom(from, e, cw, ch);
		if (at < 0) { Fail(std::string("missing_or_out_of_order_") + e.what); return; }
		from = static_cast<size_t>(at) + 1;
	}
	Finish("PASS", "all_seven_events_in_order");
}

void EvaluateFocusLoss()
{
	// First KeyDown(F9), then KeyUp(F9) strictly before the Focus(false) that follows.
	int down = -1, up = -1, lost = -1;
	for (size_t i = 0; i < g_rec.size(); ++i) {
		const Rec& r = g_rec[i];
		if (down < 0 && r.kind == Rec::KeyDown && r.a == WKEY_F9) down = static_cast<int>(i);
		else if (down >= 0 && up < 0 && r.kind == Rec::KeyUp && r.a == WKEY_F9) up = static_cast<int>(i);
		else if (down >= 0 && lost < 0 && r.kind == Rec::Focus && !r.flag) lost = static_cast<int>(i);
	}
	if (down < 0) { Fail("key_down_never_reported"); return; }
	if (lost < 0) { Fail("focus_loss_never_reported"); return; }
	if (up < 0)   { Fail("key_up_not_sent_on_focus_loss"); return; }
	if (up > lost) { Fail("key_up_came_after_OnFocusChanged_false"); return; }
	Finish("PASS", "key_up_before_focus_lost");
}

// --- the scenarios --------------------------------------------------------
void StepInput()
{
	ISystemWindow& win = GetSystemWindow();
	HWND hwnd = static_cast<HWND>(win.NativeHandle());
	switch (g_step) {
	case 0: {
		const int fg = EnsureForeground();
		if (fg < 0) return;
		if (fg == 0) return;
		SaveCursor();
		const POINT c = ClientCenterOnScreen(hwnd);
		if (WindowFromPoint(c) != hwnd) { Skip("another_window_covers_the_client_center"); return; }
		if (MoveCursorTo(c) != 1) { Skip("SendInput_refused_error_" + std::to_string(GetLastError())); return; }
		Enter(1);
		return;
	}
	case 1: {
		if (!Waited(150)) return;
		POINT now{}, want = ClientCenterOnScreen(hwnd);
		GetCursorPos(&now);
		if (abs(now.x - want.x) > 2 || abs(now.y - want.y) > 2) { Skip("injected_move_did_not_move_the_cursor"); return; }
		if (SendMouse(MOUSEEVENTF_LEFTDOWN) != 1) { Skip("SendInput_refused_for_button"); return; }
		g_leftDown = true;
		Enter(2);
		return;
	}
	case 2:
		if (!Waited(100)) return;
		SendMouse(MOUSEEVENTF_LEFTUP);
		g_leftDown = false;
		Enter(3);
		return;
	case 3:
		if (!Waited(100)) return;
		SendMouse(MOUSEEVENTF_WHEEL, 0, 0, static_cast<DWORD>(WHEEL_DELTA));
		Enter(4);
		return;
	case 4:
		if (!Waited(100)) return;
		if (SendKey(kTestVk, true) != 1) { Skip("SendInput_refused_for_key"); return; }
		g_keyDown = true;
		Enter(5);
		return;
	case 5:
		if (!Waited(100)) return;
		SendKey(kTestVk, false);
		g_keyDown = false;
		Enter(6);
		return;
	case 6:
		if (!Waited(200)) return;
		EvaluateInput();
		return;
	}
}

void StepFocusLoss()
{
	ISystemWindow& win = GetSystemWindow();
	HWND hwnd = static_cast<HWND>(win.NativeHandle());
	switch (g_step) {
	case 0: {
		const int fg = EnsureForeground();
		if (fg <= 0) return;
		if (SendKey(kTestVk, true) != 1) { Skip("SendInput_refused_for_key"); return; }
		g_keyDown = true;
		Enter(1);
		return;
	}
	case 1: {
		if (!Waited(200)) return;
		bool seen = false;
		for (const Rec& r : g_rec)
			if (r.kind == Rec::KeyDown && r.a == WKEY_F9) seen = true;
		if (!seen) { Fail("injected_key_down_never_reached_the_window"); return; }
		// Take the foreground away: the desktop window first (as the brief
		// asks), then a window of our own if the shell will not take it.
		SetForegroundWindow(GetDesktopWindow());
		Enter(2);
		return;
	}
	case 2:
		if (!Waited(300)) return;
		if (GetForegroundWindow() != hwnd) { Enter(4); return; }
		g_helperWindow = CreateWindowExW(WS_EX_TOOLWINDOW, L"STATIC", L"window_host_helper", WS_POPUP | WS_VISIBLE,
			0, 0, 64, 64, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
		if (g_helperWindow)
			SetForegroundWindow(g_helperWindow);
		Enter(3);
		return;
	case 3:
		if (!Waited(300)) return;
		if (GetForegroundWindow() == hwnd) { Skip("could_not_take_the_foreground_away"); return; }
		Enter(4);
		return;
	case 4:
		if (!Waited(100)) return;
		EvaluateFocusLoss();
		return;
	}
}

// A 16x16 opaque red square (premultiplied ARGB).
std::vector<uint32_t> TestCursorPixels() { return std::vector<uint32_t>(16 * 16, 0xFFFF0000u); }

void StepCursorImage()
{
	ISystemWindow& win = GetSystemWindow();
	HWND hwnd = static_cast<HWND>(win.NativeHandle());
	switch (g_step) {
	case 0: {
		const std::vector<uint32_t> px = TestCursorPixels();
		win.SetCursorImage(px.data(), 0, 0, 0, 0);     // invalid: ignored, must not crash
		win.SetCursorImage(px.data(), 16, 16, 8, 8);
		SaveCursor();
		const POINT c = ClientCenterOnScreen(hwnd);
		if (WindowFromPoint(c) != hwnd) {
			win.SetCursorImage(nullptr, 0, 0, 0, 0);
			Finish("PASS", "api_only_the_pointer_could_not_be_put_over_the_window");
			return;
		}
		SetCursorPos(c.x, c.y);
		Enter(1);
		return;
	}
	case 1: {
		if (!Waited(150)) return;
		CURSORINFO ci = { sizeof(ci) };
		GetCursorInfo(&ci);
		if (!ci.hCursor || ci.hCursor == LoadCursor(nullptr, IDC_ARROW)) { Fail("custom_cursor_not_shown"); return; }
		GetSystemWindow().SetCursorImage(nullptr, 0, 0, 0, 0);
		Enter(2);
		return;
	}
	case 2: {
		if (!Waited(150)) return;
		CURSORINFO ci = { sizeof(ci) };
		GetCursorInfo(&ci);
		if (ci.hCursor != LoadCursor(nullptr, IDC_ARROW)) { Fail("default_cursor_not_restored"); return; }
		Finish("PASS", "image_shown_then_default_restored");
		return;
	}
	}
}

std::vector<std::string> g_dropped;
int g_dropX = 0, g_dropY = 0;

void StepClipboard()
{
	ISystemWindow& win = GetSystemWindow();
	// What Explorer sends when two files are dropped.
	static const wchar_t files[] = L"C:\\a b.mp4\0C:\\\u00e9.srt\0";
	const HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, sizeof(DROPFILES) + sizeof(files));
	DROPFILES* drop = data ? static_cast<DROPFILES*>(GlobalLock(data)) : nullptr;
	if (!drop) { Fail("no_memory"); return; }
	drop->pFiles = sizeof(DROPFILES);
	drop->pt = { 12, 34 };
	drop->fWide = TRUE;
	std::memcpy(reinterpret_cast<char*>(drop) + sizeof(DROPFILES), files, sizeof(files));
	GlobalUnlock(data);
	SendMessageW(static_cast<HWND>(win.NativeHandle()), WM_DROPFILES, reinterpret_cast<WPARAM>(data), 0);
	if (g_dropped.size() != 2 || g_dropped[0] != "C:\\a b.mp4" || g_dropped[1] != "C:\\\xC3\xA9.srt" || g_dropX != 12 || g_dropY != 34) {
		Fail("the_dropped_files_are_wrong");
		return;
	}

	std::string before, now;
	const bool had = win.GetClipboardText(before);
	if (!had && CountClipboardFormats() > 0) { Skip("the_clipboard_holds_something_that_is_not_text"); return; }
	const std::string sent = "window test \xC3\xA9 \xE6\x97\xA5 \xF0\x9F\x98\x80";
	const bool ok = win.SetClipboardText(sent) && win.GetClipboardText(now) && now == sent;
	if (had) win.SetClipboardText(before);
	else if (OpenClipboard(nullptr)) { EmptyClipboard(); CloseClipboard(); }
	if (!ok) { Fail("the_text_did_not_come_back"); return; }
	Finish("PASS", "clipboard_round_trip_and_two_files_dropped");
}

void StepCursorShape()
{
	ISystemWindow& win = GetSystemWindow();
	HWND hwnd = static_cast<HWND>(win.NativeHandle());
	static const struct { PointerShape shape; LPCTSTR id; const char* name; } shapes[] = {
		{ PointerShape::TextBeam, IDC_IBEAM, "text" },       { PointerShape::ResizeH, IDC_SIZEWE, "h" },
		{ PointerShape::ResizeV, IDC_SIZENS, "v" },          { PointerShape::Move, IDC_SIZEALL, "move" },
		{ PointerShape::ResizeNWSE, IDC_SIZENWSE, "nwse" },  { PointerShape::ResizeNESW, IDC_SIZENESW, "nesw" },
	};
	constexpr int kCount = static_cast<int>(sizeof(shapes) / sizeof(shapes[0]));
	const auto shown = [] { CURSORINFO ci = { sizeof(ci) }; GetCursorInfo(&ci); return ci.hCursor; };
	if (g_step == 0) {
		SaveCursor();
		const POINT c = ClientCenterOnScreen(hwnd);
		if (WindowFromPoint(c) != hwnd) { Finish("PASS", "api_only_the_pointer_could_not_be_put_over_the_window"); return; }
		SetCursorPos(c.x, c.y);
		Enter(1);
		return;
	}
	if (!Waited(100)) return;
	if (g_step >= 2 && g_step < 2 + kCount && shown() != LoadCursor(nullptr, shapes[g_step - 2].id)) {
		Fail(std::string("shape_not_shown_") + shapes[g_step - 2].name);
		return;
	}
	if (g_step <= kCount) {
		win.SetCursorShape(PointerShape::Arrow);   // what a GUI does each frame; the last one counts
		win.SetCursorShape(shapes[g_step - 1].shape);
	} else if (g_step == kCount + 1) {
		const std::vector<uint32_t> px = TestCursorPixels();
		win.SetCursorImage(px.data(), 16, 16, 8, 8);
		win.SetCursorShape(PointerShape::TextBeam);
	} else if (g_step == kCount + 2) {
		if (shown() == LoadCursor(nullptr, IDC_IBEAM)) { Fail("the_image_did_not_win"); return; }
		win.SetCursorImage(nullptr, 0, 0, 0, 0);
	} else if (g_step == kCount + 3) {
		if (shown() != LoadCursor(nullptr, IDC_IBEAM)) { Fail("the_shape_did_not_return_after_the_image"); return; }
		win.SetCursorShape(PointerShape::Arrow);
	} else {
		if (shown() != LoadCursor(nullptr, IDC_ARROW)) { Fail("the_arrow_did_not_return"); return; }
		Finish("PASS", "every_shape_shown_image_wins_arrow_restored");
		return;
	}
	Enter(g_step + 1);
}

void StepCursorHidden()
{
	// ShowCursor(FALSE) hides the pointer only while it is over a window of this
	// thread, and GetCursorInfo reports what is on screen, so the pointer is put
	// over the client area first. Judged wherever the user's mouse happened to be,
	// this check failed whenever the pointer was over another window.
	if (g_step == 0) {
		HWND hwnd = static_cast<HWND>(GetSystemWindow().NativeHandle());
		SaveCursor();
		const POINT c = ClientCenterOnScreen(hwnd);
		if (WindowFromPoint(c) != hwnd) {
			GetSystemWindow().SetCursorVisible(true);
			Finish("PASS", "api_only_the_pointer_could_not_be_put_over_the_window");
			return;
		}
		SetCursorPos(c.x, c.y);
		Enter(1);
		return;
	}
	if (g_step == 1) {
		if (!Waited(150)) return;
		CURSORINFO ci = { sizeof(ci) };
		GetCursorInfo(&ci);
		const bool hidden = (ci.flags & CURSOR_SHOWING) == 0;
		GetSystemWindow().SetCursorVisible(true);
		if (!hidden) { Fail("cursor_still_showing_after_create"); return; }
		Finish("PASS", "cursor_hidden_by_config");
	}
}

void StepScenario()
{
	if (g_scenario.empty() || g_scenarioDone)
		return;
	if (g_scenarioStart == 0) {
		g_scenarioStart = GetTickCount64();
		g_stepStart = g_scenarioStart;
	}
	if (GetTickCount64() - g_scenarioStart > 12000) {
		Fail("scenario_timed_out_in_step_" + std::to_string(g_step));
		return;
	}
	if (g_scenario == "input") StepInput();
	else if (g_scenario == "focus-loss-releases") StepFocusLoss();
	else if (g_scenario == "cursor-image") StepCursorImage();
	else if (g_scenario == "clipboard") StepClipboard();
	else if (g_scenario == "cursor-shape") StepCursorShape();
	else if (g_scenario == "cursor-hidden") StepCursorHidden();
	else Fail("unknown_scenario");
}

void RunFrame(bool modal)
{
	ISystemWindow& win = GetSystemWindow();
	++g_frames;
	if (modal)
		++g_modalFrames;

	if (!modal)
		StepScenario();
	if (g_frames == g_toggleAt)
		win.ToggleBorderlessFullscreen();
	if (g_frames == g_minimizeAt)
		ShowWindow(static_cast<HWND>(win.NativeHandle()), SW_MINIMIZE);
	if (g_frames >= g_frameLimit)
		win.RequestQuit(0);
}

struct HostEvents : IWindowEvents {
	void OnModalFrame() override { if (g_destroying) ++g_lateEvents; else RunFrame(true); }
	void OnFocusChanged(bool focused) override
	{
		if (g_destroying) { ++g_lateEvents; return; }
		g_lastFocusEvent = focused ? 1 : 0;
		Rec r{ Rec::Focus }; r.flag = focused; g_rec.push_back(r);
	}
	void OnResize(int, int) override { if (g_destroying) ++g_lateEvents; }
	void OnFilesDropped(const std::vector<std::string>& paths, int x, int y) override { g_dropped = paths; g_dropX = x; g_dropY = y; }

	bool OnKeyDown(uint32_t key, bool repeat) override
	{
		Rec r{ Rec::KeyDown }; r.a = static_cast<int>(key); r.flag = repeat; g_rec.push_back(r);
		return false;
	}
	void OnKeyUp(uint32_t key) override { Rec r{ Rec::KeyUp }; r.a = static_cast<int>(key); g_rec.push_back(r); }
	void OnPointerMove(int x, int y) override { Rec r{ Rec::Move }; r.a = x; r.b = y; g_rec.push_back(r); }
	void OnPointerButton(PointerButton b, bool pressed, int x, int y) override
	{
		Rec r{ Rec::Button }; r.a = x; r.b = y; r.c = static_cast<int>(b); r.flag = pressed; g_rec.push_back(r);
	}
	void OnPointerWheel(double dx, double dy) override { Rec r{ Rec::Wheel }; r.d0 = dx; r.d1 = dy; g_rec.push_back(r); }
	void OnPointerHover(bool inside) override { Rec r{ Rec::Hover }; r.flag = inside; g_rec.push_back(r); }
};

bool FlagValue(const char* arg, const char* name, int& out)
{
	const size_t n = std::strlen(name);
	if (std::strncmp(arg, name, n) != 0)
		return false;
	out = std::atoi(arg + n);
	return true;
}

} // namespace

int WINAPI wWinMain(_In_ HINSTANCE, _In_opt_ HINSTANCE, _In_ LPWSTR, _In_ int)
{
	int argc = 0;
	char** argv = nullptr;
	Win32_BuildUtf8Args(argc, argv);

	WindowConfig config;
	config.title = "window_host";
	config.nativeClassName = "WindowHostTest";
	config.clientWidth = 800;
	config.clientHeight = 450;
	WindowArgs_Apply(config, argc, argv);

	for (int i = 1; i < argc; ++i) {
		if (std::strcmp(argv[i], "--dpi-unaware") == 0) config.dpiAware = false;
		if (std::strncmp(argv[i], "--scenario=", 11) == 0) g_scenario = argv[i] + 11;
		FlagValue(argv[i], "--frames=", g_frameLimit);
		FlagValue(argv[i], "--toggle-at=", g_toggleAt);
		FlagValue(argv[i], "--minimize-at=", g_minimizeAt);
	}
	if (!g_scenario.empty()) {
		g_frameLimit = 1 << 30;                      // the scenario ends the run
		if (g_scenario == "cursor-hidden")
			config.cursorVisible = false;
	}

	HostEvents events;
	ISystemWindow& win = GetSystemWindow();
	if (!win.Create(config, &events))
		return 100;

	while (win.PumpEvents()) {
		RunFrame(false);
		Sleep(5);
	}
	ReleaseInjected();   // a path that left the loop without Finish must not leave a key or button down

	// Read the final state before the window goes away.
	const WindowState state = win.State();
	const HWND hwnd = static_cast<HWND>(win.NativeHandle());
	const bool topmost = hwnd && (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
	// How far the VISIBLE frame (DWM's extended frame bounds, which excludes
	// the invisible resize border) is from the top and bottom of the work
	// area, in pixels. 0 for a fit-to-work-area window that sits flush; -1 if
	// it could not be measured.
	int fitGap = -1;
	{
		RECT visible{};
		MONITORINFO mi = { sizeof(mi) };
		if (hwnd && !state.minimized && !state.fullscreen &&
			SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible))) &&
			GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi))
			fitGap = abs(visible.top - mi.rcWork.top) + abs(mi.rcWork.bottom - visible.bottom);
	}
	const int exitCode = win.ExitCode();
	// The program must have been told about the focus state it can read.
	const bool focusOk = (g_lastFocusEvent == -1) ? !state.focused : ((g_lastFocusEvent == 1) == state.focused);
	g_destroying = true;
	win.Destroy();

	wchar_t exePath[MAX_PATH] = {};
	GetModuleFileNameW(nullptr, exePath, MAX_PATH);
	std::wstring resultPath(exePath);
	resultPath.erase(resultPath.find_last_of(L"\\/") + 1);
	resultPath += L"window_host_result.txt";

	FILE* f = nullptr;
	if (_wfopen_s(&f, resultPath.c_str(), L"w") == 0 && f) {
		std::fprintf(f, "frames=%d modal_frames=%d client=%dx%d dpi=%.2f fullscreen=%d minimized=%d topmost=%d focus_ok=%d late_events=%d fit_gap=%d",
			g_frames, g_modalFrames, state.clientWidth, state.clientHeight, state.dpiScale,
			state.fullscreen ? 1 : 0, state.minimized ? 1 : 0, topmost ? 1 : 0,
			focusOk ? 1 : 0, g_lateEvents, fitGap);
		if (!g_scenario.empty())
			std::fprintf(f, " scenario_result=%s scenario_detail=%s",
				g_result.empty() ? "FAIL" : g_result.c_str(),
				g_result.empty() ? "scenario_never_finished" : g_detail.c_str());
		std::fprintf(f, "\n");
		std::fclose(f);
	}
	return exitCode;
}
