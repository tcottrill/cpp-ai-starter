// Unit tests for WindowArgs_Apply: generic window flags into WindowConfig.
#include "window_args.h"
#include <cmath>
#include <cstdio>
#include <vector>

static int g_failures = 0;

static void Check(bool ok, const char* name)
{
	std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok) ++g_failures;
}

// Runs WindowArgs_Apply on "exe" followed by the given arguments.
static int Apply(WindowConfig& c, std::vector<const char*> args)
{
	args.insert(args.begin(), "exe");
	return WindowArgs_Apply(c, static_cast<int>(args.size()), args.data());
}

int main()
{
	{
		WindowConfig c;
		const int n = Apply(c, { "-fullscreen", "-width", "1280", "-height", "720" });
		Check(n == 3 && c.fullscreen && c.clientWidth == 1280 && c.clientHeight == 720, "Args_SizeAndMode");
	}
	{
		WindowConfig c;
		c.fullscreen = true;
		Apply(c, { "-windowed" });
		Check(!c.fullscreen, "Args_WindowedOverridesIni");
	}
	{
		WindowConfig c;
		c.startingMonitorId = "X";
		Apply(c, { "-monitor", "0" });
		Check(c.startingMonitor == 1 && c.startingMonitorId.empty(), "Args_MonitorClearsId");
	}
	{
		WindowConfig c;
		Apply(c, { "-monitor", "2", "-monitorid", "ABC" });
		Check(c.startingMonitor == 2 && c.startingMonitorId == "ABC", "Args_MonitorIdKept");
	}
	{
		WindowConfig c;
		Apply(c, { "-aspect", "16:9" });
		Check(std::fabs(c.aspectRatio - 1.7777778f) < 1e-5f && c.fitAspectToWorkArea, "Args_Aspect");
	}
	{
		WindowConfig c;
		const int n = Apply(c, { "-aspect", "0:9" });
		Check(n == 0 && c.aspectRatio == 0.0f && !c.fitAspectToWorkArea, "Args_BadAspectIgnored");
	}
	{
		WindowConfig c;
		const int n = Apply(c, { "-width" });
		Check(n == 0 && c.clientWidth == 1280, "Args_MissingValue");
	}
	{
		WindowConfig c;
		Apply(c, { "-clip", "-noclip" });
		Check(!c.cursorClip && !c.cursorClipAllowed, "Args_NoClipIsFinal");
	}
	{
		WindowConfig c;
		const int n = Apply(c, { "--scene=ifgame", "-nocenter", "--autoexit=1" });
		Check(n == 1 && !c.center, "Args_UnknownSkipped");
	}

	std::printf("%d failure(s)\n", g_failures);
	return g_failures;
}
