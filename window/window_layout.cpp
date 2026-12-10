#include "window_layout.h"

#include <cmath>

namespace winlayout {

static int RoundToInt(float v)
{
	return static_cast<int>(std::lround(v));
}

SysRect ClassicWindowRect(int clientW, int clientH, FrameSize frame,
                          const SysRect& workArea, bool center)
{
	const int windowW = clientW + frame.w;
	const int windowH = clientH + frame.h;

	int x = workArea.left;
	int y = workArea.top;
	if (center) {
		x = workArea.left + (workArea.width()  - windowW) / 2;
		y = workArea.top  + (workArea.height() - windowH) / 2;
		if (x < workArea.left) x = workArea.left;
		if (y < workArea.top)  y = workArea.top;
	}

	return SysRect{ x, y, x + windowW, y + windowH };
}

SysRect AspectFitWindowRect(float aspect, FrameSize frame, const SysRect& workArea,
                            int* outClientW, int* outClientH)
{
	const int screenW = workArea.width();
	const int screenH = workArea.height();

	int clientH = screenH - frame.h;
	int clientW = RoundToInt(static_cast<float>(clientH) * aspect);

	// Too wide for the work area: use the full width and derive the height.
	if (clientW + frame.w > screenW) {
		clientW = screenW - frame.w;
		clientH = RoundToInt(static_cast<float>(clientW) / aspect);
	}

	const int windowW = clientW + frame.w;
	const int windowH = clientH + frame.h;
	const int x = workArea.left + (screenW - windowW) / 2;
	const int y = workArea.top  + (screenH - windowH) / 2;

	if (outClientW) *outClientW = clientW;
	if (outClientH) *outClientH = clientH;
	return SysRect{ x, y, x + windowW, y + windowH };
}

SysRect ConstrainSizingRect(const SysRect& proposed, SizingEdge edge, FrameSize frame,
                            float aspect, int minClientW, int minClientH)
{
	int clientW = proposed.width()  - frame.w;
	int clientH = proposed.height() - frame.h;

	const bool heightDrives = (edge == SizingEdge::Top || edge == SizingEdge::Bottom);
	if (heightDrives) {
		if (clientH < minClientH) clientH = minClientH;
		clientW = RoundToInt(static_cast<float>(clientH) * aspect);
	}
	else {
		if (clientW < minClientW) clientW = minClientW;
		clientH = RoundToInt(static_cast<float>(clientW) / aspect);
	}

	// The derived side can still be under its own minimum (a wide aspect with
	// a narrow width, say). Raise it and re-derive the other.
	if (clientW < minClientW) {
		clientW = minClientW;
		clientH = RoundToInt(static_cast<float>(clientW) / aspect);
	}
	if (clientH < minClientH) {
		clientH = minClientH;
		clientW = RoundToInt(static_cast<float>(clientH) * aspect);
	}

	const int fullW = clientW + frame.w;
	const int fullH = clientH + frame.h;

	const bool dragLeft = (edge == SizingEdge::Left || edge == SizingEdge::TopLeft || edge == SizingEdge::BottomLeft);
	const bool dragTop  = (edge == SizingEdge::Top  || edge == SizingEdge::TopLeft || edge == SizingEdge::TopRight);

	SysRect out = proposed;
	if (dragLeft) out.left   = out.right  - fullW;
	else          out.right  = out.left   + fullW;
	if (dragTop)  out.top    = out.bottom - fullH;
	else          out.bottom = out.top    + fullH;
	return out;
}

SysRect ExpandByInset(const SysRect& visibleRect, FrameInset inset)
{
	return SysRect{ visibleRect.left - inset.left, visibleRect.top - inset.top,
	                visibleRect.right + inset.right, visibleRect.bottom + inset.bottom };
}

void MinTrackSize(int minClientW, int minClientH, FrameSize frame, int* outW, int* outH)
{
	if (outW) *outW = minClientW + frame.w;
	if (outH) *outH = minClientH + frame.h;
}

} // namespace winlayout
