// Unit tests for SortMonitors and PickMonitor: pure, no display needed.
#include "x11_monitors.h"

#include <cstdio>
#include <string>
#include <vector>

static int g_failures = 0;

static void Check(bool ok, const char* name)
{
	std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok) ++g_failures;
}

static LinuxMonitor Mon(const char* id, int left, int top, bool primary)
{
	LinuxMonitor m;
	m.rect = SysRect{ left, top, left + 1920, top + 1080 };
	m.work = m.rect;
	m.id = id;
	m.primary = primary;
	m.refreshHz = 60.0;
	return m;
}

int main()
{
	// B to the right, A primary at the origin, C to the left.
	std::vector<LinuxMonitor> v = { Mon("B", 1920, 0, false), Mon("A", 0, 0, true), Mon("C", -1280, 0, false) };
	SortMonitors(v);
	Check(v.size() == 3 && v[0].id == "A" && v[1].id == "C" && v[2].id == "B", "Sort_PrimaryFirstThenLeftToRight");

	// Same left: top breaks the tie.
	std::vector<LinuxMonitor> t = { Mon("low", 0, 1080, false), Mon("P", 5000, 0, true), Mon("high", 0, 0, false) };
	SortMonitors(t);
	Check(t[0].id == "P" && t[1].id == "high" && t[2].id == "low", "Sort_TopBreaksTies");

	Check(PickMonitor(v, 1, "") == 0, "Pick_NumberOneIsPrimary");
	Check(PickMonitor(v, 2, "") == 1, "Pick_NumberTwo");
	Check(PickMonitor(v, 3, "") == 2, "Pick_NumberThree");
	Check(PickMonitor(v, 9, "") == 0, "Pick_OutOfRangeIsZero");
	Check(PickMonitor(v, 0, "") == 0, "Pick_ZeroIsZero");
	Check(PickMonitor(v, -4, "") == 0, "Pick_NegativeIsZero");
	Check(PickMonitor(v, 1, "B") == 2, "Pick_IdWinsOverNumber");
	Check(PickMonitor(v, 2, "gone") == 1, "Pick_UnknownIdFallsBackToNumber");
	Check(PickMonitor(v, 9, "gone") == 0, "Pick_UnknownIdAndBadNumber");
	Check(PickMonitor(std::vector<LinuxMonitor>(), 2, "x") == 0, "Pick_EmptyListIsZero");

	std::printf("%d failure(s)\n", g_failures);
	return g_failures;
}
