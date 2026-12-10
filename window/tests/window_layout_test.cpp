// Unit tests for window_layout: pure rect math, no window needed.
#include "window_layout.h"
#include <cstdio>

static int g_failures = 0;

static void Check(bool ok, const char* name)
{
	std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok) ++g_failures;
}

static bool Same(const SysRect& r, int l, int t, int rr, int b)
{
	const bool ok = r.left == l && r.top == t && r.right == rr && r.bottom == b;
	if (!ok)
		std::printf("  got {%d,%d,%d,%d} want {%d,%d,%d,%d}\n", r.left, r.top, r.right, r.bottom, l, t, rr, b);
	return ok;
}

int main()
{
	using namespace winlayout;
	const FrameSize frame{ 16, 39 };
	const float aspect = 16.0f / 9.0f;
	int w = 0, h = 0;

	Check(Same(ClassicWindowRect(1920, 1080, frame, SysRect{ 0, 0, 3840, 2112 }, true), 952, 496, 2888, 1615),
		"ClassicWindowRect_Centered");
	Check(Same(ClassicWindowRect(1920, 1080, frame, SysRect{ 0, 0, 3840, 2112 }, false), 0, 0, 1936, 1119),
		"ClassicWindowRect_NotCentered");
	Check(Same(ClassicWindowRect(1280, 720, frame, SysRect{ 3840, 0, 5760, 1032 }, true), 4152, 136, 5448, 895),
		"ClassicWindowRect_SecondMonitor");
	Check(Same(ClassicWindowRect(3840, 2160, frame, SysRect{ 0, 0, 2560, 1392 }, true), 0, 0, 3856, 2199),
		"ClassicWindowRect_LargerThanWorkArea");

	Check(Same(AspectFitWindowRect(aspect, frame, SysRect{ 0, 0, 2560, 1392 }, &w, &h), 69, 0, 2490, 1392)
		&& w == 2405 && h == 1353, "AspectFit_HeightLimited");
	Check(Same(AspectFitWindowRect(aspect, frame, SysRect{ 0, 0, 1040, 1000 }, &w, &h), 0, 192, 1040, 807)
		&& w == 1024 && h == 576, "AspectFit_WidthLimited");

	Check(Same(ConstrainSizingRect(SysRect{ 100, 100, 1140, 900 }, SizingEdge::Right, frame, aspect, 320, 240),
		100, 100, 1140, 715), "Sizing_RightEdge");
	Check(Same(ConstrainSizingRect(SysRect{ 100, 100, 1140, 859 }, SizingEdge::Bottom, frame, aspect, 320, 240),
		100, 100, 1396, 859), "Sizing_BottomEdge");
	Check(Same(ConstrainSizingRect(SysRect{ 100, 100, 1140, 900 }, SizingEdge::TopLeft, frame, aspect, 320, 240),
		100, 285, 1140, 900), "Sizing_TopLeftCorner");
	Check(Same(ConstrainSizingRect(SysRect{ 0, 0, 116, 500 }, SizingEdge::Right, frame, aspect, 320, 240),
		0, 0, 443, 279), "Sizing_MinimumFromWidth");
	Check(Same(ConstrainSizingRect(SysRect{ 0, 400, 1000, 500 }, SizingEdge::Top, frame, aspect, 320, 240),
		0, 221, 443, 500), "Sizing_MinimumFromHeight");

	MinTrackSize(320, 240, frame, &w, &h);
	Check(w == 336 && h == 279, "MinTrackSize_AddsFrame");

	Check(Same(ExpandByInset(SysRect{ 0, 0, 2560, 1392 }, FrameInset{ 7, 0, 7, 7 }), -7, 0, 2567, 1399),
		"ExpandByInset_Win11");

	std::printf("%d failure(s)\n", g_failures);
	return g_failures;
}
