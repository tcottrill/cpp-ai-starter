// Unit test for LinuxWindow_ApplyArgs: -x11 and -wayland set the backend
// preference, the last one wins, and the result says whether either was seen.
// No display needed.
#include <cstdio>

#include "linux_private.h"

static int g_failures = 0;

static void Check(bool ok, const char* name)
{
	std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok) ++g_failures;
}

int main()
{
	{
		LinuxWindow_SetBackendPreference(LinuxBackend::Auto);
		char a0[] = "prog", a1[] = "-wayland", a2[] = "-x11";
		char* argv[] = { a0, a1, a2 };
		const bool seen = LinuxWindow_ApplyArgs(3, argv);
		Check(seen, "Args_WaylandThenX11_ReturnsTrue");
		Check(LinuxWindow_BackendPreference() == LinuxBackend::X11, "Args_LastOneWins_X11");
	}
	{
		LinuxWindow_SetBackendPreference(LinuxBackend::Auto);
		char a0[] = "prog", a1[] = "-x11", a2[] = "-wayland";
		char* argv[] = { a0, a1, a2 };
		Check(LinuxWindow_ApplyArgs(3, argv), "Args_X11ThenWayland_ReturnsTrue");
		Check(LinuxWindow_BackendPreference() == LinuxBackend::Wayland, "Args_LastOneWins_Wayland");
	}
	{
		LinuxWindow_SetBackendPreference(LinuxBackend::Wayland);
		char a0[] = "prog";
		char* argv[] = { a0 };
		const bool seen = LinuxWindow_ApplyArgs(1, argv);
		Check(!seen, "Args_NoFlags_ReturnsFalse");
		Check(LinuxWindow_BackendPreference() == LinuxBackend::Wayland, "Args_NoFlags_LeavesPreferenceAlone");
	}
	{
		LinuxWindow_SetBackendPreference(LinuxBackend::Auto);
		char a0[] = "prog", a1[] = "--scene=menu", a2[] = "-x11extra", a3[] = "x11";
		char* argv[] = { a0, a1, a2, a3 };
		Check(!LinuxWindow_ApplyArgs(4, argv), "Args_OtherArguments_AreNotFlags");
		Check(LinuxWindow_BackendPreference() == LinuxBackend::Auto, "Args_OtherArguments_LeavePreferenceAlone");
	}
	{
		LinuxWindow_SetBackendPreference(LinuxBackend::Auto);
		Check(!LinuxWindow_ApplyArgs(0, nullptr), "Args_EmptyArgv_ReturnsFalse");
		char* argv[] = { nullptr, nullptr };
		Check(!LinuxWindow_ApplyArgs(2, argv), "Args_NullEntries_AreSkipped");
	}
	{
		LinuxWindow_SetBackendPreference(LinuxBackend::Auto);
		char a0[] = "-wayland";   // argv[0] is the program, not a flag
		char* argv[] = { a0 };
		Check(!LinuxWindow_ApplyArgs(1, argv), "Args_ProgramNameIsNeverAFlag");
		Check(LinuxWindow_BackendPreference() == LinuxBackend::Auto, "Args_ProgramNameLeavesPreferenceAlone");
	}

	if (g_failures) {
		std::printf("FAIL: %d check(s) failed\n", g_failures);
		return 1;
	}
	std::printf("PASS: linux_args_test\n");
	return 0;
}
