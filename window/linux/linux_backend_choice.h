#pragma once
// ===========================================================================
// linux_backend_choice.h - which Linux backend to use. Pure: the environment
// is passed in, nothing is read from the process or the display.
// ===========================================================================
#include <string>
#include "linux_private.h"

// The environment values the choice looks at; nullptr = variable not set.
struct LinuxEnv {
	const char* waylandDisplay;           // WAYLAND_DISPLAY
	const char* gamescopeWaylandDisplay;  // GAMESCOPE_WAYLAND_DISPLAY
	const char* xdgCurrentDesktop;        // XDG_CURRENT_DESKTOP
	const char* overrideVar;              // SHARED_WINDOW_BACKEND: x11 | wayland
};

struct BackendDecision {
	LinuxBackend backend;        // X11 or Wayland, never Auto
	std::string  reason;         // for the first log line
	bool         warnNoWaylandBuild;
};

// Rules, in order: the override variable beats the preference; an explicit
// Wayland is honored even under gamescope; explicit Wayland without a Wayland
// build gives X11 with warnNoWaylandBuild; Auto under gamescope gives X11;
// Auto with an empty WAYLAND_DISPLAY gives X11; otherwise Wayland.
BackendDecision ChooseLinuxBackend(LinuxBackend preference, const LinuxEnv& env, bool buildHasWayland);

// GAMESCOPE_WAYLAND_DISPLAY set, or XDG_CURRENT_DESKTOP containing "gamescope".
bool IsGamescope(const LinuxEnv& env);
