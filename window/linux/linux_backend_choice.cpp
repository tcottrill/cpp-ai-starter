#include "linux_backend_choice.h"
#include <cctype>
#include <cstring>

namespace {

bool EqualsNoCase(const char* a, const char* b)
{
	for (; *a && *b; ++a, ++b)
		if (std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b)))
			return false;
	return *a == *b;
}

bool ContainsNoCase(const char* text, const char* needle)
{
	const size_t n = std::strlen(needle);
	for (; *text; ++text) {
		size_t i = 0;
		while (i < n && text[i] &&
			std::tolower(static_cast<unsigned char>(text[i])) == std::tolower(static_cast<unsigned char>(needle[i])))
			++i;
		if (i == n)
			return true;
	}
	return false;
}

bool NonEmpty(const char* s) { return s && *s; }

BackendDecision Decide(LinuxBackend b, const char* reason)
{
	return BackendDecision{ b, reason, false };
}

} // namespace

bool IsGamescope(const LinuxEnv& env)
{
	return NonEmpty(env.gamescopeWaylandDisplay) ||
		(NonEmpty(env.xdgCurrentDesktop) && ContainsNoCase(env.xdgCurrentDesktop, "gamescope"));
}

BackendDecision ChooseLinuxBackend(LinuxBackend preference, const LinuxEnv& env, bool buildHasWayland)
{
	const char* source = "program preference";
	if (NonEmpty(env.overrideVar)) {
		if (EqualsNoCase(env.overrideVar, "x11")) {
			preference = LinuxBackend::X11;
			source = "SHARED_WINDOW_BACKEND=x11";
		} else if (EqualsNoCase(env.overrideVar, "wayland")) {
			preference = LinuxBackend::Wayland;
			source = "SHARED_WINDOW_BACKEND=wayland";
		}
		// Any other value is ignored and the preference stands.
	}

	if (preference == LinuxBackend::X11)
		return Decide(LinuxBackend::X11, source == std::string("program preference") ? "X11 requested" : source);

	if (preference == LinuxBackend::Wayland) {
		if (!buildHasWayland) {
			BackendDecision d = Decide(LinuxBackend::X11, "Wayland requested but this build has no Wayland backend");
			d.warnNoWaylandBuild = true;
			return d;
		}
		return Decide(LinuxBackend::Wayland, source == std::string("program preference") ? "Wayland requested" : source);
	}

	// Auto.
	if (!buildHasWayland) {
		// Say so only where Wayland would have been picked: a build without
		// Wayland is the reason this session runs through XWayland.
		BackendDecision d = Decide(LinuxBackend::X11, "auto: this build has no Wayland backend");
		d.warnNoWaylandBuild = NonEmpty(env.waylandDisplay) && !IsGamescope(env);
		return d;
	}
	if (IsGamescope(env))
		return Decide(LinuxBackend::X11, "auto: running under gamescope, using its X server");
	if (!NonEmpty(env.waylandDisplay))
		return Decide(LinuxBackend::X11, "auto: WAYLAND_DISPLAY is not set");
	return Decide(LinuxBackend::Wayland, "auto: Wayland session");
}
