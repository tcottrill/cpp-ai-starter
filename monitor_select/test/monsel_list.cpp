// monsel_list.exe [number] [deviceId]
// Prints every monitor, then the result of monsel::Select(number, deviceId).
#include "..\monitor_select.h"
#include <cstdio>
#include <cstdlib>

int main(int argc, char** argv)
{
	std::printf("%s", monsel::DescribeAll().c_str());

	int number = (argc > 1) ? std::atoi(argv[1]) : 1;
	std::string id = (argc > 2) ? argv[2] : "";

	std::string reason;
	monsel::MonitorDesc m = monsel::Select(number, id, &reason);
	std::printf("\nSelect(%d, \"%s\") -> monitor %d (%ld,%ld)-(%ld,%ld) \"%s\"\n  reason: %s\n",
	            number, id.c_str(), m.number,
	            m.monitorRect.left, m.monitorRect.top, m.monitorRect.right, m.monitorRect.bottom,
	            m.friendlyName.c_str(), reason.c_str());
	return 0;
}
