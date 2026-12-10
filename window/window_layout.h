#pragma once
// ===========================================================================
// window_layout.h - pure window rect math. No platform headers, no window:
// every function is a calculation on numbers, so it is unit tested directly
// (window/tests/window_layout_test.cpp).
//
// All sizes are physical pixels. "Client" is the drawable area; "frame" is
// what the title bar and borders add around it; a window rect is the two
// together, in screen coordinates.
// ===========================================================================
#include "sys_window.h"

namespace winlayout {

// What the non-client frame adds to the client size (both sides summed).
struct FrameSize { int w = 0; int h = 0; };

// Which edge or corner the user is dragging. Values equal Win32 WMSZ_* so the
// Win32 backend can cast WM_SIZING's wParam.
enum class SizingEdge {
	Left = 1, Right = 2, Top = 3, TopLeft = 4, TopRight = 5,
	Bottom = 6, BottomLeft = 7, BottomRight = 8
};

// Window rect for a client of clientW x clientH. Centered in the work area, or
// at its origin when center is false. The top-left never leaves the work area,
// so the title bar stays reachable when the window is larger than the screen.
SysRect ClassicWindowRect(int clientW, int clientH, FrameSize frame,
                          const SysRect& workArea, bool center);

// Largest window whose client has the given aspect (width / height) and that
// fits the work area, centered. Uses the full height first; if that is too
// wide, the full width. outClientW / outClientH receive the client size.
SysRect AspectFitWindowRect(float aspect, FrameSize frame, const SysRect& workArea,
                            int* outClientW, int* outClientH);

// Adjusts the rect proposed during an interactive resize so the client keeps
// the given aspect and both minimums. Top and Bottom drive the height (the
// width follows, growing to the right); every other edge or corner drives the
// width (the height follows, growing downward unless a top edge is dragged).
// The edge opposite the dragged one never moves.
SysRect ConstrainSizingRect(const SysRect& proposed, SizingEdge edge, FrameSize frame,
                            float aspect, int minClientW, int minClientH);

// The invisible resize border Windows 10/11 keeps outside the visible window
// frame: a window rect is larger than what the user sees by this much on each
// side. All zero when there is none.
struct FrameInset { int left = 0, top = 0, right = 0, bottom = 0; };

// The window rect whose VISIBLE frame is visibleRect.
SysRect ExpandByInset(const SysRect& visibleRect, FrameInset inset);

// Smallest whole-window size for a minimum client size.
void MinTrackSize(int minClientW, int minClientH, FrameSize frame, int* outW, int* outH);

} // namespace winlayout
