#pragma once
// display_refresh.h -- refresh rate of the display a window is on.
//
// Platform layer. One implementation per OS: display_refresh_win32.cpp today;
// a Linux port adds its own (XRandR / Wayland output / SDL display mode) with
// the same signature. nativeWindow is the OS window handle (HWND on Win32).

// Exact current rate in Hz (e.g. 59.94, not a rounded 59). 60 if unknown.
double Display_QueryRefreshHz(void* nativeWindow);
