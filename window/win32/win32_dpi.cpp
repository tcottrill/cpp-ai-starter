#include "win32_dpi.h"

#include <dwmapi.h>
#include <shellscalingapi.h>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shcore.lib")

void Win32_EnableDpiAwareness()
{
	static bool s_done = false;
	if (s_done)
		return;
	s_done = true;

	if (SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) {
		Win32_Log(0, "DPI awareness set to PerMonitorV2");
		return;
	}

	// ERROR_ACCESS_DENIED means it was already set, by a manifest or an
	// earlier call. Anything else is worth knowing about.
	const DWORD err = GetLastError();
	if (err == ERROR_ACCESS_DENIED)
		Win32_Log(0, "DPI awareness was already set for this process");
	else
		Win32_Log(2, "SetProcessDpiAwarenessContext failed: %lu", err);
}

float Win32_DpiScaleForWindow(HWND hwnd)
{
	if (!hwnd)
		return 1.0f;
	const UINT dpi = GetDpiForWindow(hwnd);
	return dpi ? static_cast<float>(dpi) / 96.0f : 1.0f;
}

UINT Win32_DpiForMonitorRect(const RECT& screenRect)
{
	const POINT center = {
		screenRect.left + (screenRect.right - screenRect.left) / 2,
		screenRect.top + (screenRect.bottom - screenRect.top) / 2
	};
	HMONITOR mon = MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST);
	UINT dpiX = 96, dpiY = 96;
	if (mon && SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) && dpiX > 0)
		return dpiX;
	return 96;
}

winlayout::FrameSize Win32_FrameSizeForDpi(DWORD style, DWORD exStyle, UINT dpi)
{
	winlayout::FrameSize frame;
	RECT tmp = { 0, 0, 100, 100 }; // dummy client rect
	if (AdjustWindowRectExForDpi(&tmp, style, FALSE, exStyle, dpi ? dpi : 96)) {
		frame.w = (tmp.right - tmp.left) - 100;
		frame.h = (tmp.bottom - tmp.top) - 100;
	}
	return frame;
}

winlayout::FrameInset Win32_QueryFrameInset(HWND hwnd)
{
	winlayout::FrameInset inset;
	RECT outer{}, visible{};
	if (!hwnd || !GetWindowRect(hwnd, &outer))
		return inset;
	if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &visible, sizeof(visible))))
		return inset;

	inset.left   = visible.left - outer.left;
	inset.top    = visible.top - outer.top;
	inset.right  = outer.right - visible.right;
	inset.bottom = outer.bottom - visible.bottom;

	// A nonsense answer (negative, or implausibly large) means "unknown".
	const int limit = 64;
	if (inset.left < 0 || inset.top < 0 || inset.right < 0 || inset.bottom < 0 ||
		inset.left > limit || inset.top > limit || inset.right > limit || inset.bottom > limit)
		return winlayout::FrameInset{};
	return inset;
}

void Win32_DisableRoundedCorners(HWND hwnd)
{
	if (!hwnd)
		return;
	const DWM_WINDOW_CORNER_PREFERENCE preference = DWMWCP_DONOTROUND;
	// Fails on Windows 10, which has no such attribute and no rounded corners.
	DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &preference, sizeof(preference));
}

void Win32_DisableNCRendering(HWND hwnd)
{
	if (!hwnd)
		return;
	const DWMNCRENDERINGPOLICY policy = DWMNCRP_DISABLED;
	DwmSetWindowAttribute(hwnd, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
}
