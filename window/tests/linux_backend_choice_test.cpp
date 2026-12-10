// Unit tests for ChooseLinuxBackend: pure decision table, no display needed.
#include "linux_backend_choice.h"
#include <cstdio>

static int g_failures = 0;

static void Check(bool ok, const char* name)
{
	std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
	if (!ok) ++g_failures;
}

int main()
{
	{
		const LinuxEnv e{ "wayland-0", nullptr, "GNOME", nullptr };
		const BackendDecision d = ChooseLinuxBackend(LinuxBackend::Auto, e, true);
		Check(d.backend == LinuxBackend::Wayland && !d.warnNoWaylandBuild && !d.reason.empty(), "Choice_AutoWaylandSession");
	}
	{
		const LinuxEnv e{ "wayland-0", "gamescope-0", "GNOME", nullptr };
		Check(ChooseLinuxBackend(LinuxBackend::Auto, e, true).backend == LinuxBackend::X11, "Choice_AutoGamescopeVar");
	}
	{
		const LinuxEnv e{ "wayland-0", nullptr, "gamescope", nullptr };
		Check(ChooseLinuxBackend(LinuxBackend::Auto, e, true).backend == LinuxBackend::X11, "Choice_AutoGamescopeDesktop");
	}
	{
		const LinuxEnv e{ "", nullptr, "GNOME", nullptr };
		Check(ChooseLinuxBackend(LinuxBackend::Auto, e, true).backend == LinuxBackend::X11, "Choice_AutoEmptyWaylandDisplay");
	}
	{
		const LinuxEnv e{ nullptr, nullptr, nullptr, nullptr };
		Check(ChooseLinuxBackend(LinuxBackend::Auto, e, true).backend == LinuxBackend::X11, "Choice_AutoNoWaylandDisplay");
	}
	{
		const LinuxEnv e{ "wayland-0", "gamescope-0", "gamescope", nullptr };
		Check(ChooseLinuxBackend(LinuxBackend::Wayland, e, true).backend == LinuxBackend::Wayland, "Choice_ExplicitWaylandUnderGamescope");
	}
	{
		const LinuxEnv e{ "wayland-0", nullptr, "GNOME", nullptr };
		const BackendDecision d = ChooseLinuxBackend(LinuxBackend::Wayland, e, false);
		Check(d.backend == LinuxBackend::X11 && d.warnNoWaylandBuild, "Choice_ExplicitWaylandNoBuild");
	}
	{
		const LinuxEnv wl{ "wayland-0", nullptr, "GNOME", nullptr };
		const LinuxEnv x{ nullptr, nullptr, "GNOME", nullptr };
		const BackendDecision a = ChooseLinuxBackend(LinuxBackend::Auto, wl, false);
		const BackendDecision b = ChooseLinuxBackend(LinuxBackend::Auto, x, false);
		Check(a.backend == LinuxBackend::X11 && a.warnNoWaylandBuild &&
			b.backend == LinuxBackend::X11 && !b.warnNoWaylandBuild, "Choice_AutoNoBuildWarnsOnlyInWaylandSession");
	}
	{
		const LinuxEnv e{ "wayland-0", nullptr, "GNOME", "WAYLAND" };
		Check(ChooseLinuxBackend(LinuxBackend::X11, e, true).backend == LinuxBackend::Wayland, "Choice_OverrideWaylandBeatsPreference");
	}
	{
		const LinuxEnv e{ "wayland-0", nullptr, "GNOME", "x11" };
		Check(ChooseLinuxBackend(LinuxBackend::Auto, e, true).backend == LinuxBackend::X11, "Choice_OverrideX11BeatsAuto");
	}
	{
		const LinuxEnv e{ "wayland-0", nullptr, "GNOME", "bogus" };
		Check(ChooseLinuxBackend(LinuxBackend::Auto, e, true).backend == LinuxBackend::Wayland, "Choice_UnknownOverrideIgnored");
	}
	{
		const LinuxEnv e{ nullptr, nullptr, "KDE", nullptr };
		const LinuxEnv g{ nullptr, nullptr, "Valve:GameScope", nullptr };
		Check(!IsGamescope(e) && IsGamescope(g), "Choice_IsGamescopeCaseInsensitive");
	}

	std::printf("%d failure(s)\n", g_failures);
	return g_failures;
}
