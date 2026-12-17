// ===========================================================================
// win32_window.cpp - the Win32 window: creation, the window procedure,
// borderless fullscreen, cursor confinement, DPI and monitor changes.
//
// Includes nothing from a game. What a program needs to know arrives through
// IWindowEvents; what the contract has no event for goes through
// IWin32MessageHook.
// ===========================================================================
#include "win32_window.h"

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

#include <windowsx.h>
#include <dxgi1_6.h>
#pragma comment(lib, "dxgi.lib")

#include "monitor_select.h"
#include "win32_dpi.h"
#include <shellapi.h>
#include "win32_system_settings.h"
#include "window_layout.h"

namespace {

// Input the program has been told is down. On focus loss each is reported up,
// so the program never keeps a key or button stuck.
bool g_keyHeld[256] = {};
bool g_buttonHeld[5] = {};
bool g_pointerInside = false;     // between the first WM_MOUSEMOVE and WM_MOUSELEAVE
HCURSOR g_customCursor = nullptr; // from SetCursorImage; ours to destroy
PointerShape g_pointerShape = PointerShape::Arrow;   // from SetCursorShape

// ---------------------------------------------------------------------------
// State. One window per process.
// ---------------------------------------------------------------------------
HWND               g_hWnd = nullptr;
WindowConfig       g_config;
WindowState        g_state;
Win32WindowState   g_win32;
IWindowEvents*     g_events = nullptr;
IWin32MessageHook* g_hook = nullptr;
void             (*g_logCallback)(int, const char*) = nullptr;

bool g_quitRequested = false;
int  g_exitCode = 0;
bool g_cursorClipEnabled = false;   // what the program asked for; g_state.cursorClipped is what is in effect

// Style and outer rect to go back to when leaving fullscreen. Computed at
// Create even for a fullscreen start, so there is always somewhere to return to.
DWORD g_windowedStyle = 0;
DWORD g_windowedExStyle = 0;

std::wstring g_className;

constexpr UINT_PTR kModalFrameTimerId = 0x4D46; // 'MF'
constexpr DWORD kFullscreenStyle   = WS_POPUP;
constexpr DWORD kFullscreenExStyle = WS_EX_APPWINDOW;

IWindowEvents& Events()
{
	static IWindowEvents s_none;
	return g_events ? *g_events : s_none;
}

std::wstring Utf8ToWide(const std::string& utf8)
{
	if (utf8.empty())
		return std::wstring();
	const int chars = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
	if (chars <= 1)
		return std::wstring();
	std::wstring out(static_cast<size_t>(chars - 1), L'\0');
	MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, &out[0], chars);
	return out;
}

std::string WideToUtf8(const wchar_t* wide)
{
	const int bytes = wide ? WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr) : 0;
	if (bytes <= 1)
		return std::string();
	std::string out(static_cast<size_t>(bytes - 1), '\0');
	WideCharToMultiByte(CP_UTF8, 0, wide, -1, &out[0], bytes, nullptr, nullptr);
	return out;
}

// The clipboard is one for the whole system; another program may have it open for a moment.
bool OpenClipboardPatiently(HWND hwnd)
{
	for (int i = 0; i < 10; ++i) {
		if (OpenClipboard(hwnd))
			return true;
		Sleep(5);
	}
	return false;
}

// The aspect the client is held to while resizing.
float ClientAspect()
{
	if (g_config.aspectRatio > 0.0f)
		return g_config.aspectRatio;
	if (g_config.clientWidth > 0 && g_config.clientHeight > 0)
		return static_cast<float>(g_config.clientWidth) / static_cast<float>(g_config.clientHeight);
	return 16.0f / 9.0f;
}

RECT WorkAreaForMonitorRect(const RECT& monitorRect)
{
	const POINT center = {
		monitorRect.left + (monitorRect.right - monitorRect.left) / 2,
		monitorRect.top + (monitorRect.bottom - monitorRect.top) / 2
	};
	HMONITOR mon = MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST);
	MONITORINFO mi = { sizeof(mi) };
	if (mon && GetMonitorInfo(mon, &mi))
		return mi.rcWork;
	return monitorRect;
}

// Style and outer rect of the windowed form of this window on the given
// monitor. No window is needed; this is how a fullscreen start still knows
// where ALT+ENTER should put it.
void ComputeWindowedPlacement(const RECT& monitorRect, DWORD& style, DWORD& exStyle, SysRect& rect)
{
	exStyle = WS_EX_APPWINDOW;
	const SysRect workArea = FromWin32Rect(WorkAreaForMonitorRect(monitorRect));
	const UINT dpi = Win32_DpiForMonitorRect(monitorRect);

	if (g_config.fitAspectToWorkArea) {
		// Sized by the work area, so the user does not resize it.
		style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
		rect = winlayout::AspectFitWindowRect(ClientAspect(), Win32_FrameSizeForDpi(style, exStyle, dpi),
			workArea, nullptr, nullptr);
		return;
	}

	style = WS_OVERLAPPEDWINDOW | WS_CLIPSIBLINGS | WS_CLIPCHILDREN;
	if (!g_config.resizable)
		style &= ~(WS_THICKFRAME | WS_MAXIMIZEBOX);
	rect = winlayout::ClassicWindowRect(g_config.clientWidth, g_config.clientHeight,
		Win32_FrameSizeForDpi(style, exStyle, dpi), workArea, g_config.center);
}

// Fit-to-work-area: ComputeWindowedPlacement sizes the window as if the whole
// window rect were visible, but Windows 10/11 keep an invisible resize border
// outside the frame the user sees, which leaves a gap around the window. The
// border can only be measured on a visible, windowed window, so this runs the
// first time the window is in that state: at Create, on first leaving
// fullscreen, or on first restore from minimized. Once.
bool g_fitInsetPending = false;

void ApplyFitInset(HWND hwnd)
{
	if (!g_fitInsetPending || !hwnd || g_state.fullscreen || IsIconic(hwnd) || !IsWindowVisible(hwnd))
		return;
	g_fitInsetPending = false;   // before SetWindowPos: its WM_SIZE comes back here

	const winlayout::FrameInset inset = Win32_QueryFrameInset(hwnd);
	if (!(inset.left || inset.top || inset.right || inset.bottom))
		return;

	winlayout::FrameSize frame = Win32_FrameSizeForDpi(g_win32.style, g_win32.exStyle, GetDpiForWindow(hwnd));
	frame.w -= inset.left + inset.right;
	frame.h -= inset.top + inset.bottom;
	const SysRect workArea = FromWin32Rect(WorkAreaForMonitorRect(monsel::FromWindow(hwnd).monitorRect));
	const SysRect outer = winlayout::ExpandByInset(
		winlayout::AspectFitWindowRect(ClientAspect(), frame, workArea, nullptr, nullptr), inset);
	SetWindowPos(hwnd, nullptr, outer.left, outer.top, outer.width(), outer.height(),
		SWP_NOZORDER | SWP_NOACTIVATE);
	g_state.windowedRect = outer;
}

void RecordClientSize(HWND hwnd)
{
	RECT client{};
	if (GetClientRect(hwnd, &client)) {
		g_state.clientWidth = client.right - client.left;
		g_state.clientHeight = client.bottom - client.top;
	}
}

// ---------------------------------------------------------------------------
// The system's cursor for a shape; nullptr for the arrow, which is the window
// class's own cursor. System cursors are shared: never destroyed.
HCURSOR ShapeCursor(PointerShape shape)
{
	switch (shape) {
	case PointerShape::TextBeam:   return LoadCursor(nullptr, IDC_IBEAM);
	case PointerShape::ResizeH:    return LoadCursor(nullptr, IDC_SIZEWE);
	case PointerShape::ResizeV:    return LoadCursor(nullptr, IDC_SIZENS);
	case PointerShape::Move:       return LoadCursor(nullptr, IDC_SIZEALL);
	case PointerShape::ResizeNWSE: return LoadCursor(nullptr, IDC_SIZENWSE);
	case PointerShape::ResizeNESW: return LoadCursor(nullptr, IDC_SIZENESW);
	case PointerShape::Arrow:      break;
	}
	return nullptr;
}

// Shows a changed image or shape now if the pointer is over the client area:
// the system only asks again when the pointer next moves.
void RefreshCursor()
{
	if (!g_hWnd)
		return;
	POINT p{};
	RECT client{};
	if (GetCursorPos(&p) && WindowFromPoint(p) == g_hWnd && ScreenToClient(g_hWnd, &p) &&
	    GetClientRect(g_hWnd, &client) && PtInRect(&client, p))
		SendMessage(g_hWnd, WM_SETCURSOR, reinterpret_cast<WPARAM>(g_hWnd), MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
}

// Cursor confinement. The cursor is clipped to the client area only while the
// program asked for it, the run allows it, and the window really is the
// active, visible, focused window.
// ---------------------------------------------------------------------------
void UpdateCursorState()
{
	const bool isActive = g_hWnd && g_state.focused && !g_state.minimized &&
		IsWindowVisible(g_hWnd) && GetForegroundWindow() == g_hWnd && GetFocus() == g_hWnd;

	const bool shouldClip = g_config.cursorClipAllowed && g_cursorClipEnabled && isActive;
	if (shouldClip) {
		RECT rect{};
		GetClientRect(g_hWnd, &rect);
		POINT tl = { rect.left, rect.top };
		POINT br = { rect.right, rect.bottom };
		ClientToScreen(g_hWnd, &tl);
		ClientToScreen(g_hWnd, &br);
		RECT clipRect = { tl.x, tl.y, br.x, br.y };
		if (clipRect.right > clipRect.left && clipRect.bottom > clipRect.top)
			g_state.cursorClipped = ClipCursor(&clipRect) != FALSE;
	}
	else if (g_state.cursorClipped) {
		ClipCursor(nullptr);
		g_state.cursorClipped = false;
	}
}

void SetActive(bool active)
{
	Win32_SetActiveAppSettings(active, g_config.suppressAccessibilityPrompts, g_config.keepAwakeWhileActive);
}

// Reports every key and button the program was told is down as released, and
// gives back the mouse capture taken for a held button.
void ReleaseHeldInput()
{
	for (int vk = 0; vk < 256; ++vk) {
		if (g_keyHeld[vk]) {
			g_keyHeld[vk] = false;
			Events().OnKeyUp(static_cast<uint32_t>(vk));
		}
	}
	int px = 0, py = 0;
	bool havePos = false;
	for (int b = 0; b < 5; ++b) {
		if (g_buttonHeld[b]) {
			g_buttonHeld[b] = false;
			if (!havePos) {
				GetSystemWindow().GetMousePos(&px, &py);
				havePos = true;
			}
			Events().OnPointerButton(static_cast<PointerButton>(b), false, px, py);
		}
	}
	if (g_hWnd && GetCapture() == g_hWnd)
		ReleaseCapture();
}

void SetFocused(bool focused)
{
	const bool changed = (g_state.focused != focused);
	if (!focused)
		ReleaseHeldInput();      // before OnFocusChanged(false), so the program sees keys up first
	g_state.focused = focused;
	if (changed)
		Events().OnFocusChanged(focused);
	UpdateCursorState();
}

// ---------------------------------------------------------------------------
// Fullscreen. Borderless: a WS_POPUP window covering the monitor the window
// is on. Never topmost: a borderless window that covers the monitor already
// hides the taskbar while it is the foreground window, and topmost would keep
// it above other apps after ALT+TAB.
// ---------------------------------------------------------------------------
void EnterFullscreen(HWND hwnd)
{
	RECT outer{};
	if (GetWindowRect(hwnd, &outer))
		g_state.windowedRect = FromWin32Rect(outer);

	SetWindowLongPtr(hwnd, GWL_STYLE, kFullscreenStyle);
	SetWindowLongPtr(hwnd, GWL_EXSTYLE, kFullscreenExStyle);
	g_win32.style = kFullscreenStyle;
	g_win32.exStyle = kFullscreenExStyle;

	RECT screen = monsel::FromWindow(hwnd).monitorRect;
	if (screen.right <= screen.left || screen.bottom <= screen.top)
		screen = monsel::Primary().monitorRect;

	g_state.fullscreen = true;
	SetWindowPos(hwnd, HWND_TOP, screen.left, screen.top,
		screen.right - screen.left, screen.bottom - screen.top,
		SWP_FRAMECHANGED | SWP_SHOWWINDOW);
}

void LeaveFullscreen(HWND hwnd)
{
	RECT wr = ToWin32Rect(g_state.windowedRect);
	int w = wr.right - wr.left;
	int h = wr.bottom - wr.top;

	// The monitor it was on may have been disconnected.
	if (w <= 0 || h <= 0 || !monsel::IsRectVisible(wr)) {
		DWORD style = 0, exStyle = 0;
		SysRect rect;
		ComputeWindowedPlacement(monsel::FromWindow(hwnd).monitorRect, style, exStyle, rect);
		wr = ToWin32Rect(rect);
		w = wr.right - wr.left;
		h = wr.bottom - wr.top;
	}

	SetWindowLongPtr(hwnd, GWL_STYLE, g_windowedStyle);
	SetWindowLongPtr(hwnd, GWL_EXSTYLE, g_windowedExStyle);
	g_win32.style = g_windowedStyle;
	g_win32.exStyle = g_windowedExStyle;

	g_state.fullscreen = false;
	SetWindowPos(hwnd, HWND_NOTOPMOST, wr.left, wr.top, w, h, SWP_FRAMECHANGED | SWP_SHOWWINDOW);

	// First time windowed after a fullscreen start: see ApplyFitInset.
	ApplyFitInset(hwnd);
}

void ToggleFullscreen(HWND hwnd)
{
	if (!hwnd)
		return;
	if (g_state.fullscreen) LeaveFullscreen(hwnd);
	else                    EnterFullscreen(hwnd);

	RecordClientSize(hwnd);
	UpdateCursorState();
	Win32_Log(0, "Window is now %s, client %d x %d",
		g_state.fullscreen ? "borderless fullscreen" : "windowed", g_state.clientWidth, g_state.clientHeight);
}

// A button changed state. The mouse is captured while any button is held, so
// the release reaches the program even when it happens outside the window and
// a button is never left stuck down.
void HandleButton(HWND hWnd, PointerButton button, bool pressed, LPARAM lParam)
{
	const int index = static_cast<int>(button);
	if (pressed) {
		if (GetCapture() != hWnd)
			SetCapture(hWnd);
		g_buttonHeld[index] = true;
	}
	else {
		g_buttonHeld[index] = false;
		bool any = false;
		for (bool held : g_buttonHeld)
			any = any || held;
		if (!any && GetCapture() == hWnd)
			ReleaseCapture();
	}
	Events().OnPointerButton(button, pressed, GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
}

// ---------------------------------------------------------------------------
// Window procedure
// ---------------------------------------------------------------------------
LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
	if (g_hook) {
		LRESULT hookResult = 0;
		if (g_hook->OnMessage(hWnd, msg, wParam, lParam, &hookResult))
			return hookResult;
	}

	switch (msg)
	{
	case WM_CLOSE:
		if (Events().OnCloseRequested()) {
			g_cursorClipEnabled = false;
			UpdateCursorState();
			GetSystemWindow().RequestQuit(0);
		}
		return 0;

	case WM_DESTROY:
		if (g_state.cursorClipped) {
			ClipCursor(nullptr);
			g_state.cursorClipped = false;
		}
		return 0;

	case WM_DROPFILES:
	{
		const HDROP drop = reinterpret_cast<HDROP>(wParam);
		std::vector<std::string> paths;
		const UINT count = DragQueryFileW(drop, 0xFFFFFFFFu, nullptr, 0);
		for (UINT i = 0; i < count; ++i) {
			std::wstring path(DragQueryFileW(drop, i, nullptr, 0) + 1u, L'\0');
			if (DragQueryFileW(drop, i, &path[0], static_cast<UINT>(path.size())))
				paths.push_back(WideToUtf8(path.c_str()));
		}
		POINT at{};
		DragQueryPoint(drop, &at);
		DragFinish(drop);
		if (!paths.empty())
			Events().OnFilesDropped(paths, at.x, at.y);
		return 0;
	}

	case WM_CHAR:
		Events().OnTextInput(static_cast<uint32_t>(wParam));
		return 0;

	case WM_SIZE:
	{
		g_state.clientWidth = LOWORD(lParam);
		g_state.clientHeight = HIWORD(lParam);
		g_state.minimized = (wParam == SIZE_MINIMIZED);

		// Only record the size and tell the program. No renderer call here:
		// WM_SIZE can arrive between a frame's viewport setup and its draws.
		if (!g_state.minimized) {
			g_state.dpiScale = Win32_DpiScaleForWindow(hWnd);
			Events().OnResize(g_state.clientWidth, g_state.clientHeight);
			// First restore after a minimized start: see ApplyFitInset.
			if (hWnd == g_hWnd)
				ApplyFitInset(hWnd);
		}
		UpdateCursorState();
		return 0;
	}

	case WM_SYSCOMMAND:
		switch (wParam & 0xFFF0)
		{
		case SC_KEYMENU:
			// No ALT system menu: it would pause the game.
			return 0;
		case SC_SCREENSAVE:
		case SC_MONITORPOWER:
			// No screensaver or display sleep while the game has focus (pad
			// play sends no keyboard or mouse input).
			if (g_config.keepAwakeWhileActive && g_state.focused)
				return 0;
			break;
		}
		break;

	case WM_SIZING:
	{
		if (g_state.fullscreen || !g_config.lockAspect)
			return TRUE;
		RECT* rect = reinterpret_cast<RECT*>(lParam);
		const winlayout::FrameSize frame = Win32_FrameSizeForDpi(g_win32.style, g_win32.exStyle, GetDpiForWindow(hWnd));
		*rect = ToWin32Rect(winlayout::ConstrainSizingRect(FromWin32Rect(*rect),
			static_cast<winlayout::SizingEdge>(wParam), frame, ClientAspect(),
			g_config.minClientWidth, g_config.minClientHeight));
		return TRUE;
	}

	case WM_GETMINMAXINFO:
	{
		// The limit is for the whole window, so add the frame to the minimum
		// client size. Styles are read from the window: this message also
		// arrives during CreateWindowEx, before g_win32 is filled in.
		auto* minmax = reinterpret_cast<MINMAXINFO*>(lParam);
		const winlayout::FrameSize frame = Win32_FrameSizeForDpi(
			static_cast<DWORD>(GetWindowLongPtr(hWnd, GWL_STYLE)),
			static_cast<DWORD>(GetWindowLongPtr(hWnd, GWL_EXSTYLE)),
			GetDpiForWindow(hWnd));
		int minW = 0, minH = 0;
		winlayout::MinTrackSize(g_config.minClientWidth, g_config.minClientHeight, frame, &minW, &minH);
		minmax->ptMinTrackSize.x = minW;
		minmax->ptMinTrackSize.y = minH;
		return 0;
	}

	case WM_GETDPISCALEDSIZE:
	{
		// Sent (Per-Monitor V2 only) before WM_DPICHANGED when the window
		// moves to a monitor with different scaling. The frame is about to
		// change thickness; answer with the window size that keeps the CLIENT
		// at its current pixel size, so a 1920x1080 game stays 1920x1080.
		RECT client{};
		if (!GetClientRect(hWnd, &client))
			break;
		const winlayout::FrameSize frame = Win32_FrameSizeForDpi(
			static_cast<DWORD>(GetWindowLongPtr(hWnd, GWL_STYLE)),
			static_cast<DWORD>(GetWindowLongPtr(hWnd, GWL_EXSTYLE)),
			static_cast<UINT>(wParam));
		SIZE* size = reinterpret_cast<SIZE*>(lParam);
		size->cx = (client.right - client.left) + frame.w;
		size->cy = (client.bottom - client.top) + frame.h;
		return TRUE;
	}

	case WM_DPICHANGED:
	{
		g_state.dpiScale = static_cast<float>(HIWORD(wParam)) / 96.0f;
		Win32_Log(0, "WM_DPICHANGED: dpi scale now %.2f", g_state.dpiScale);

		if (g_state.fullscreen) {
			// Fullscreen follows the monitor it is on, not the suggested rect.
			const RECT r = monsel::FromWindow(hWnd).monitorRect;
			SetWindowPos(hWnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
				SWP_NOZORDER | SWP_NOACTIVATE);
		}
		else {
			// The suggested rect already has the size WM_GETDPISCALEDSIZE
			// answered with. WM_SIZE records the client size.
			const RECT* r = reinterpret_cast<const RECT*>(lParam);
			SetWindowPos(hWnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
				SWP_NOZORDER | SWP_NOACTIVATE);
		}
		Events().OnDpiChanged(g_state.dpiScale);
		return 0;
	}

	case WM_ENTERSIZEMOVE:
	case WM_ENTERMENULOOP:
		// Dragging, resizing or an open system menu runs a modal loop inside
		// DefWindowProc: PumpEvents does not return until it ends. A timer
		// keeps the program's frames (and its audio) running meanwhile.
		SetTimer(hWnd, kModalFrameTimerId, USER_TIMER_MINIMUM, nullptr);
		break;

	case WM_EXITSIZEMOVE:
	case WM_EXITMENULOOP:
		KillTimer(hWnd, kModalFrameTimerId);
		break;

	case WM_TIMER:
		if (wParam == kModalFrameTimerId) {
			Events().OnModalFrame();

			// A quit asked for while the modal loop runs (by that frame, or
			// by a WM_CLOSE from the taskbar during a drag) must not be lost:
			// the modal loop takes a WM_QUIT it dequeues and carries on,
			// leaving the app running. So end the modal loop here and post
			// the quit again for PumpEvents. g_quitRequested covers the case
			// where the loop already swallowed the message.
			MSG quit{};
			const bool gotQuit = PeekMessage(&quit, nullptr, WM_QUIT, WM_QUIT, PM_REMOVE) != FALSE;
			if (gotQuit || g_quitRequested) {
				if (gotQuit)
					g_exitCode = static_cast<int>(quit.wParam);
				g_quitRequested = true;
				KillTimer(hWnd, kModalFrameTimerId);
				SendMessage(hWnd, WM_CANCELMODE, 0, 0);
				PostQuitMessage(g_exitCode);
			}
			return 0;
		}
		break;

	case WM_SYSKEYDOWN:
		if (g_config.altEnterTogglesFullscreen && wParam == VK_RETURN && (GetKeyState(VK_MENU) & 0x8000)) {
			ToggleFullscreen(hWnd);
			return 0;
		}
		break;

	case WM_ERASEBKGND:
		// The renderer paints the whole client area; erasing would flicker.
		return 1;

	case WM_LBUTTONDOWN:
	case WM_RBUTTONDOWN:
		// A click must never opt the user into cursor confinement, but it is
		// a good moment to re-evaluate it.
		UpdateCursorState();
		HandleButton(hWnd, msg == WM_LBUTTONDOWN ? PointerButton::Left : PointerButton::Right, true, lParam);
		return 0;

	case WM_LBUTTONUP:
		HandleButton(hWnd, PointerButton::Left, false, lParam);
		return 0;
	case WM_RBUTTONUP:
		HandleButton(hWnd, PointerButton::Right, false, lParam);
		return 0;
	case WM_MBUTTONDOWN:
		HandleButton(hWnd, PointerButton::Middle, true, lParam);
		return 0;
	case WM_MBUTTONUP:
		HandleButton(hWnd, PointerButton::Middle, false, lParam);
		return 0;
	case WM_XBUTTONDOWN:
	case WM_XBUTTONUP:
		HandleButton(hWnd, GET_XBUTTON_WPARAM(wParam) == XBUTTON1 ? PointerButton::X1 : PointerButton::X2,
			msg == WM_XBUTTONDOWN, lParam);
		return TRUE;                 // the documented answer to the X button messages

	case WM_MOUSEMOVE:
		if (!g_pointerInside) {
			g_pointerInside = true;
			TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, hWnd, 0 };
			TrackMouseEvent(&track);
			Events().OnPointerHover(true);
		}
		Events().OnPointerMove(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam));
		return 0;

	case WM_MOUSELEAVE:
		if (g_pointerInside) {
			g_pointerInside = false;
			Events().OnPointerHover(false);
		}
		return 0;

	case WM_MOUSEWHEEL:
		Events().OnPointerWheel(0.0, GET_WHEEL_DELTA_WPARAM(wParam) / static_cast<double>(WHEEL_DELTA));
		return 0;

	case WM_MOUSEHWHEEL:
		Events().OnPointerWheel(GET_WHEEL_DELTA_WPARAM(wParam) / static_cast<double>(WHEEL_DELTA), 0.0);
		return 0;

	case WM_SETCURSOR:
		// The program's own image or shape over the client area; everywhere else (the
		// frame, the resize borders) the system's cursors. A message hook that
		// handled the message got here first and returned.
		if (g_customCursor && LOWORD(lParam) == HTCLIENT) {
			SetCursor(g_customCursor);
			return TRUE;
		}
		if (LOWORD(lParam) == HTCLIENT) {
			if (HCURSOR shape = ShapeCursor(g_pointerShape)) {
				SetCursor(shape);
				return TRUE;
			}
		}
		break;

	case WM_KEYDOWN:
		if (wParam < 256)
			g_keyHeld[wParam] = true;
		if (Events().OnKeyDown(static_cast<uint32_t>(wParam), (lParam & (1LL << 30)) != 0))
			return 0;
		break;

	case WM_KEYUP:
	case WM_SYSKEYUP:
		if (wParam < 256)
			g_keyHeld[wParam] = false;
		Events().OnKeyUp(static_cast<uint32_t>(wParam));
		if (msg == WM_KEYUP)
			return 0;
		break;

	case WM_KILLFOCUS:
		SetFocused(false);
		return 0;

	case WM_SETFOCUS:
		SetFocused(true);
		return 0;

	case WM_ACTIVATEAPP:
		SetActive(wParam != 0);
		SetFocused(wParam != 0);
		return 0;

	case WM_DISPLAYCHANGE:
	{
		// Keep the window visible after monitor topology changes.
		RECT cur{};
		if (!GetWindowRect(hWnd, &cur))
			break;

		if (g_state.fullscreen) {
			const RECT r = monsel::FromWindow(hWnd).monitorRect;
			if (r.left != cur.left || r.top != cur.top || r.right != cur.right || r.bottom != cur.bottom) {
				Win32_Log(0, "WM_DISPLAYCHANGE: re-fitting borderless fullscreen to (%ld,%ld)-(%ld,%ld)",
					r.left, r.top, r.right, r.bottom);
				SetWindowPos(hWnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
					SWP_NOZORDER | SWP_NOACTIVATE);
			}
		}
		else if (!monsel::IsRectVisible(cur)) {
			const RECT r = monsel::CenterInWorkArea(cur.right - cur.left, cur.bottom - cur.top, monsel::Primary());
			Win32_Log(0, "WM_DISPLAYCHANGE: window no longer visible, moving to primary monitor at (%ld,%ld)",
				r.left, r.top);
			SetWindowPos(hWnd, nullptr, r.left, r.top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
		}
		break;
	}
	}

	return DefWindowProc(hWnd, msg, wParam, lParam);
}

} // namespace

// ===========================================================================
// Public and private-header functions
// ===========================================================================
void Window_SetLogCallback(void (*callback)(int level, const char* message))
{
	g_logCallback = callback;
}

void Win32_Log(int level, const char* fmt, ...)
{
	if (!g_logCallback || !fmt)
		return;
	char buf[1024];
	va_list args;
	va_start(args, fmt);
	vsnprintf(buf, sizeof(buf), fmt, args);
	va_end(args);
	g_logCallback(level, buf);
}

Win32WindowState& GetWin32WindowState() { return g_win32; }
HWND win_get_window() { return g_hWnd; }
void Win32Window_SetMessageHook(IWin32MessageHook* hook) { g_hook = hook; }

ISystemWindow& GetSystemWindow()
{
	static Win32Window s_window;
	return s_window;
}

// ===========================================================================
// Win32Window
// ===========================================================================
bool Win32Window::Create(const WindowConfig& config, IWindowEvents* events)
{
	if (g_hWnd)
		return false;

	g_config = config;
	g_events = events;
	g_state = WindowState{};
	g_quitRequested = false;
	g_exitCode = 0;
	g_cursorClipEnabled = config.cursorClip;
	std::fill(std::begin(g_keyHeld), std::end(g_keyHeld), false);
	std::fill(std::begin(g_buttonHeld), std::end(g_buttonHeld), false);
	g_pointerInside = false;

	// Before any monitor rect is read or any window exists.
	if (g_config.dpiAware)
		Win32_EnableDpiAwareness();

	const HINSTANCE hInstance = GetModuleHandleW(nullptr);
	g_className = Utf8ToWide(g_config.nativeClassName);

	WNDCLASSEXW wc = { sizeof(wc) };
	wc.lpfnWndProc = WndProc;
	wc.hInstance = hInstance;
	wc.lpszClassName = g_className.c_str();
	wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
	// A private DC: an OpenGL context needs one, and it makes GetDC(hwnd)
	// return the same DC every time with nothing to release.
	wc.style = CS_OWNDC;
	if (g_config.iconResourceId) {
		wc.hIcon = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(g_config.iconResourceId),
			IMAGE_ICON, 0, 0, LR_DEFAULTSIZE | LR_SHARED));
		wc.hIconSm = static_cast<HICON>(LoadImageW(hInstance, MAKEINTRESOURCEW(g_config.iconResourceId),
			IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED));
	}
	if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
		Win32_Log(2, "RegisterClassEx failed: %lu", GetLastError());
		return false;
	}

	// Log the monitors, then pick one. Enumeration ORDER is never used: it
	// changes when the driver re-enumerates (see monitor_select).
	const std::string monitors = monsel::DescribeAll();
	for (size_t pos = 0; pos < monitors.size();) {
		size_t end = monitors.find('\n', pos);
		if (end == std::string::npos) end = monitors.size();
		Win32_Log(0, "Monitor list: %s", monitors.substr(pos, end - pos).c_str());
		pos = end + 1;
	}
	std::string reason;
	const monsel::MonitorDesc monitor = monsel::Select(g_config.startingMonitor, g_config.startingMonitorId, &reason);
	Win32_Log(0, "Starting monitor %d selected: (%ld,%ld)-(%ld,%ld) name=\"%s\" id=%s (%s)",
		monitor.number, monitor.monitorRect.left, monitor.monitorRect.top,
		monitor.monitorRect.right, monitor.monitorRect.bottom,
		monitor.friendlyName.c_str(), monitor.deviceId.c_str(), reason.c_str());

	// Always work out the windowed form, even for a fullscreen start, so
	// leaving fullscreen later has a style and a rect to go to.
	SysRect windowedRect;
	ComputeWindowedPlacement(monitor.monitorRect, g_windowedStyle, g_windowedExStyle, windowedRect);
	g_state.windowedRect = windowedRect;

	RECT createRect = ToWin32Rect(windowedRect);
	g_win32.style = g_windowedStyle;
	g_win32.exStyle = g_windowedExStyle;
	if (g_config.fullscreen) {
		createRect = monitor.monitorRect;
		g_win32.style = kFullscreenStyle;
		g_win32.exStyle = kFullscreenExStyle;
		g_state.fullscreen = true;
	}

	g_hWnd = CreateWindowExW(g_win32.exStyle, g_className.c_str(), Utf8ToWide(g_config.title).c_str(),
		g_win32.style, createRect.left, createRect.top,
		createRect.right - createRect.left, createRect.bottom - createRect.top,
		nullptr, nullptr, hInstance, nullptr);
	if (!g_hWnd) {
		Win32_Log(2, "CreateWindowEx failed: %lu", GetLastError());
		g_state.fullscreen = false;
		return false;
	}

	if (g_config.disableNC)
		Win32_DisableNCRendering(g_hWnd);
	else if (g_config.disableRoundedCorners)
		Win32_DisableRoundedCorners(g_hWnd);

	g_state.dpiScale = Win32_DpiScaleForWindow(g_hWnd);
	Win32_Log(0, "Final DPI scale factor: %.2f", g_state.dpiScale);

	DragAcceptFiles(g_hWnd, TRUE);

	// SW_SHOWDEFAULT honors how the process was started (start /min, a
	// shortcut set to "minimized", and so on).
	ShowWindow(g_hWnd, SW_SHOWDEFAULT);
	UpdateWindow(g_hWnd);

	// Fit-to-work-area needs one correction once the window is on screen in
	// its windowed form (now, or later if it starts fullscreen or minimized).
	g_fitInsetPending = g_config.fitAspectToWorkArea;
	ApplyFitInset(g_hWnd);

	// A hidden or background launch does not own desktop input. Through
	// SetFocused, so the program is told whenever this differs from what the
	// messages during ShowWindow said: the state and the events never disagree.
	g_state.minimized = IsIconic(g_hWnd) != FALSE;
	SetFocused(GetForegroundWindow() == g_hWnd && GetFocus() == g_hWnd);
	SetActive(g_state.focused);

	RecordClientSize(g_hWnd);
	Win32_Log(0, "%s client size: %d x %d", g_state.fullscreen ? "Fullscreen" : "Windowed",
		g_state.clientWidth, g_state.clientHeight);

	UpdateCursorState();

	// The window exists now, so the hide goes through the same call a program
	// would make later.
	if (!g_config.cursorVisible)
		SetCursorVisible(false);
	return true;
}

void Win32Window::Destroy()
{
	// Hand back the system-wide settings first, whatever else happens.
	SetActive(false);
	if (g_state.cursorClipped) {
		ClipCursor(nullptr);
		g_state.cursorClipped = false;
	}
	// No events from here on: DestroyWindow sends focus and activation
	// messages synchronously, and the program has usually shut down the code
	// its handlers call by the time it destroys the window.
	g_events = nullptr;
	if (g_hWnd) {
		KillTimer(g_hWnd, kModalFrameTimerId);
		DestroyWindow(g_hWnd);
		g_hWnd = nullptr;
	}
	if (g_customCursor) {
		DestroyIcon(g_customCursor);
		g_customCursor = nullptr;
	}
	g_pointerShape = PointerShape::Arrow;
	std::fill(std::begin(g_keyHeld), std::end(g_keyHeld), false);
	std::fill(std::begin(g_buttonHeld), std::end(g_buttonHeld), false);
	g_pointerInside = false;
	if (!g_className.empty()) {
		UnregisterClassW(g_className.c_str(), GetModuleHandleW(nullptr));
		g_className.clear();
	}
	g_state = WindowState{};
}

bool Win32Window::PumpEvents()
{
	MSG msg{};
	while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE)) {
		if (msg.message == WM_QUIT) {
			g_quitRequested = true;
			g_exitCode = static_cast<int>(msg.wParam);
			continue;
		}
		TranslateMessage(&msg);
		DispatchMessage(&msg);
	}
	return !g_quitRequested;
}

const WindowState& Win32Window::State() const { return g_state; }
int   Win32Window::ClientWidth()  const { return g_state.clientWidth; }
int   Win32Window::ClientHeight() const { return g_state.clientHeight; }
float Win32Window::DpiScale()     const { return g_state.dpiScale; }

void Win32Window::SetFullscreen(bool fullscreen)
{
	if (g_state.fullscreen != fullscreen)
		ToggleFullscreen(g_hWnd);
}

void Win32Window::ToggleBorderlessFullscreen()
{
	ToggleFullscreen(g_hWnd);
}

void Win32Window::SetTitle(const char* utf8)
{
	g_config.title = utf8 ? utf8 : "";
	if (g_hWnd)
		SetWindowTextW(g_hWnd, Utf8ToWide(g_config.title).c_str());
}

void Win32Window::SetCursorVisible(bool visible)
{
	if (visible) { while (ShowCursor(TRUE) < 0) {} }
	else         { while (ShowCursor(FALSE) >= 0) {} }
}

void Win32Window::EnableCursorClip(bool enable)
{
	g_cursorClipEnabled = enable;
	UpdateCursorState();
}

void Win32Window::ForceCursorClipUpdate()
{
	UpdateCursorState();
}

void Win32Window::SetMousePos(int x, int y)
{
	if (!g_hWnd)
		return;
	POINT pt = { x, y };
	ClientToScreen(g_hWnd, &pt);
	SetCursorPos(pt.x, pt.y);
}

void Win32Window::GetMousePos(int* x, int* y) const
{
	POINT pt = { 0, 0 };
	POINT origin = { 0, 0 };
	if (g_hWnd && GetCursorPos(&pt) && ClientToScreen(g_hWnd, &origin)) {
		pt.x -= origin.x;
		pt.y -= origin.y;
	}
	else {
		pt = POINT{ 0, 0 };
	}
	if (x) *x = pt.x;
	if (y) *y = pt.y;
}

void Win32Window::SetCursorImage(const uint32_t* argb, int w, int h, int hotX, int hotY)
{
	HCURSOR created = nullptr;
	if (argb) {
		if (w <= 0 || h <= 0 || w > 256 || h > 256) {
			Win32_Log(1, "SetCursorImage: size %d x %d is not usable (1 to 256 each); image ignored", w, h);
			return;
		}
		// A top-down 32-bit DIB: premultiplied ARGB is exactly what a
		// 32-bit icon bitmap with an alpha channel holds.
		BITMAPINFO bmi = {};
		bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
		bmi.bmiHeader.biWidth = w;
		bmi.bmiHeader.biHeight = -h;
		bmi.bmiHeader.biPlanes = 1;
		bmi.bmiHeader.biBitCount = 32;
		bmi.bmiHeader.biCompression = BI_RGB;
		void* bits = nullptr;
		HDC screen = GetDC(nullptr);
		HBITMAP color = CreateDIBSection(screen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
		ReleaseDC(nullptr, screen);
		HBITMAP mask = CreateBitmap(w, h, 1, 1, nullptr);   // all zero; the alpha does the shaping
		if (color && bits && mask) {
			std::memcpy(bits, argb, static_cast<size_t>(w) * static_cast<size_t>(h) * sizeof(uint32_t));
			ICONINFO info = {};
			info.fIcon = FALSE;
			info.xHotspot = static_cast<DWORD>(hotX < 0 ? 0 : (hotX >= w ? w - 1 : hotX));
			info.yHotspot = static_cast<DWORD>(hotY < 0 ? 0 : (hotY >= h ? h - 1 : hotY));
			info.hbmMask = mask;
			info.hbmColor = color;
			created = CreateIconIndirect(&info);
		}
		if (color) DeleteObject(color);
		if (mask)  DeleteObject(mask);
		if (!created) {
			Win32_Log(1, "SetCursorImage: CreateIconIndirect failed (%lu); the previous cursor stays", GetLastError());
			return;
		}
	}

	HCURSOR old = g_customCursor;
	g_customCursor = created;

	RefreshCursor();
	if (old)
		DestroyIcon(old);
}

void Win32Window::SetCursorShape(PointerShape shape)
{
	if (shape == g_pointerShape)
		return;
	g_pointerShape = shape;
	if (!g_customCursor)
		RefreshCursor();
}

bool Win32Window::GetClipboardText(std::string& utf8)
{
	utf8.clear();
	if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboardPatiently(g_hWnd))
		return false;
	bool ok = false;
	if (const HANDLE data = GetClipboardData(CF_UNICODETEXT)) {
		if (const wchar_t* wide = static_cast<const wchar_t*>(GlobalLock(data))) {
			utf8 = WideToUtf8(wide);
			GlobalUnlock(data);
			ok = true;
		}
	}
	CloseClipboard();
	return ok;
}

bool Win32Window::SetClipboardText(const std::string& utf8)
{
	const std::wstring wide = Utf8ToWide(utf8);
	const size_t bytes = (wide.size() + 1) * sizeof(wchar_t);
	const HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, bytes);
	if (!data)
		return false;
	if (void* to = GlobalLock(data)) {
		std::memcpy(to, wide.c_str(), bytes);
		GlobalUnlock(data);
	}
	bool ok = false;
	if (OpenClipboardPatiently(g_hWnd)) {
		EmptyClipboard();
		ok = SetClipboardData(CF_UNICODETEXT, data) != nullptr;   // the system owns it from here
		CloseClipboard();
	}
	if (!ok)
		GlobalFree(data);
	return ok;
}

void Win32Window::RequestQuit(int exitCode)
{
	// Flagged AND posted. The flag is what PumpEvents answers with, so the
	// request cannot be lost; the message wakes a blocked pump and is what the
	// modal-loop timer looks for (see WM_TIMER).
	g_exitCode = exitCode;
	g_quitRequested = true;
	PostQuitMessage(exitCode);
}

int Win32Window::ExitCode() const { return g_exitCode; }
void* Win32Window::NativeHandle() const { return g_hWnd; }
IPresentSurface* Win32Window::Presentation() { return &m_presentSurface; }

// ===========================================================================
// Win32PresentSurface
// ===========================================================================
void Win32PresentSurface::SwapBuffers()
{
	// The class has CS_OWNDC, so this is the window's one private DC (the DC
	// the OpenGL context was made current on) and needs no ReleaseDC.
	if (g_hWnd)
		::SwapBuffers(GetDC(g_hWnd));
}

void Win32PresentSurface::GetDrawableSize(int* w, int* h) const
{
	RECT rc{};
	if (g_hWnd)
		GetClientRect(g_hWnd, &rc);
	if (w) *w = rc.right - rc.left;
	if (h) *h = rc.bottom - rc.top;
}

const char* const* Win32PresentSurface::RequiredVkInstanceExtensions(uint32_t* count) const
{
	static const char* const kExtensions[] = { "VK_KHR_surface", "VK_KHR_win32_surface", nullptr };
	if (count) *count = 2;
	return kExtensions;
}

bool Win32PresentSurface::CreateVkSurface(void* instance, void* outSurface)
{
	if (!g_hWnd || !instance || !outSurface)
		return false;

	// Resolved from the loader at run time so this file needs no Vulkan
	// headers and the module no Vulkan link dependency. The declarations
	// below mirror vulkan_win32.h.
	struct VkWin32SurfaceCreateInfoKHR_ {
		int         sType;      // VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR
		const void* pNext;
		uint32_t    flags;
		HINSTANCE   hinstance;
		HWND        hwnd;
	};
	using PFN_VoidFunction = void (__stdcall*)(void);
	using PFN_GetInstanceProcAddr = PFN_VoidFunction (__stdcall*)(void* instance, const char* name);
	using PFN_CreateWin32Surface = int (__stdcall*)(void* instance, const VkWin32SurfaceCreateInfoKHR_* info,
		const void* allocator, void* surface);

	// The renderer has the loader open already; only load it if it is not
	// (and then leave it loaded: the surface's code lives in it).
	HMODULE loader = GetModuleHandleW(L"vulkan-1.dll");
	if (!loader)
		loader = LoadLibraryW(L"vulkan-1.dll");
	if (!loader) {
		Win32_Log(2, "CreateVkSurface: vulkan-1.dll not found");
		return false;
	}
	auto getProc = reinterpret_cast<PFN_GetInstanceProcAddr>(GetProcAddress(loader, "vkGetInstanceProcAddr"));
	auto create = getProc
		? reinterpret_cast<PFN_CreateWin32Surface>(getProc(instance, "vkCreateWin32SurfaceKHR"))
		: nullptr;
	if (!create) {
		Win32_Log(2, "CreateVkSurface: vkCreateWin32SurfaceKHR not available");
		return false;
	}

	VkWin32SurfaceCreateInfoKHR_ info{};
	info.sType = 1000009000;
	info.hinstance = GetModuleHandleW(nullptr);
	info.hwnd = g_hWnd;
	const int result = create(instance, &info, nullptr, outSurface);
	if (result != 0) {
		Win32_Log(2, "CreateVkSurface: vkCreateWin32SurfaceKHR failed (%d)", result);
		return false;
	}
	return true;
}

// Reports whether the monitor under the window has HDR on, and the peak
// luminance it advertises. The DXGI output is chosen ONLY by matching its
// HMONITOR to the window's monitor, never by enumeration index (the order
// changes when the driver re-enumerates). A new factory is made per call: a
// kept one goes stale when the display topology or the HDR switch changes.
// Callers ask rarely (swapchain creation, a slow poll), not per frame.
// Any failure returns false, which callers read as "state unknown".
bool Win32PresentSurface::QueryDisplayHdr(DisplayHdrInfo* out) const
{
	if (!out || !g_hWnd)
		return false;
	out->known = false;
	out->hdrEnabled = false;
	out->maxNits = 0.0f;

	const HMONITOR monitor = MonitorFromWindow(g_hWnd, MONITOR_DEFAULTTONEAREST);
	if (!monitor)
		return false;

	IDXGIFactory1* factory = nullptr;
	if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory))) || !factory)
		return false;

	bool found = false;
	for (UINT adapterIndex = 0; !found; ++adapterIndex) {
		IDXGIAdapter1* adapter = nullptr;
		if (factory->EnumAdapters1(adapterIndex, &adapter) == DXGI_ERROR_NOT_FOUND || !adapter)
			break;
		for (UINT outputIndex = 0; !found; ++outputIndex) {
			IDXGIOutput* output = nullptr;
			if (adapter->EnumOutputs(outputIndex, &output) == DXGI_ERROR_NOT_FOUND || !output)
				break;
			// IDXGIOutput6 needs Windows 10 1803; on older systems the query
			// fails and the state stays unknown.
			IDXGIOutput6* output6 = nullptr;
			if (SUCCEEDED(output->QueryInterface(__uuidof(IDXGIOutput6), reinterpret_cast<void**>(&output6))) && output6) {
				DXGI_OUTPUT_DESC1 desc{};
				if (SUCCEEDED(output6->GetDesc1(&desc)) && desc.Monitor == monitor) {
					out->known = true;
					out->hdrEnabled = (desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
					out->maxNits = desc.MaxLuminance;
					found = true;
				}
				output6->Release();
			}
			output->Release();
		}
		adapter->Release();
	}
	factory->Release();
	return found;
}
