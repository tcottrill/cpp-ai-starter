#pragma once
// ===========================================================================
// win32_private.h - Win32-only window state, handle and hooks.
//
// For the Win32 backend and for a program's own Win32-only glue (raw input,
// a WGL context, a custom cursor). Everything else uses sys_window.h.
// ===========================================================================
// No WIN32_LEAN_AND_MEAN / NOMINMAX here: a program's own glue includes this
// header, and it must not change which Windows declarations that code gets.
#include <windows.h>
#include "sys_window.h"

// Win32 styles of the live window.
struct Win32WindowState {
	DWORD style = 0;
	DWORD exStyle = 0;
};

Win32WindowState& GetWin32WindowState();

// The live window handle; null before Create and after Destroy.
HWND win_get_window();

// Lets a program see window messages the contract has no event for (WM_INPUT,
// WM_DEVICECHANGE, WM_SETCURSOR, ...) without the window module knowing the
// libraries those belong to.
struct IWin32MessageHook {
	virtual ~IWin32MessageHook() = default;
	// Called first for every message. Return true to stop the module handling
	// it; the window procedure then returns *result.
	virtual bool OnMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, LRESULT* result) = 0;
};

// One hook at a time; null removes it. The hook must outlive the window.
void Win32Window_SetMessageHook(IWin32MessageHook* hook);

// printf-style log line through Window_SetLogCallback. level: 0 info,
// 1 warning, 2 error.
void Win32_Log(int level, const char* fmt, ...);

// RECT <-> SysRect, used at the Win32 API boundary.
inline RECT    ToWin32Rect(const SysRect& r) { RECT o{ r.left, r.top, r.right, r.bottom }; return o; }
inline SysRect FromWin32Rect(const RECT& r) { SysRect o; o.left = r.left; o.top = r.top; o.right = r.right; o.bottom = r.bottom; return o; }
