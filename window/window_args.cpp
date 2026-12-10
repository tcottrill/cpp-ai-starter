#include "window_args.h"

#include <cstdlib>
#include <cstring>

// Parses "N:M" with both parts positive. strtol keeps this file portable
// (no sscanf_s).
static bool ParseAspect(const char* text, float& out)
{
	char* end = nullptr;
	const long n = std::strtol(text, &end, 10);
	if (end == text || *end != ':')
		return false;
	const char* second = end + 1;
	const long m = std::strtol(second, &end, 10);
	if (end == second || n <= 0 || m <= 0)
		return false;
	out = static_cast<float>(n) / static_cast<float>(m);
	return true;
}

int WindowArgs_Apply(WindowConfig& config, int argc, const char* const* argv)
{
	int applied = 0;

	for (int i = 1; i < argc; ++i)
	{
		const char* arg = argv[i];
		if (!arg)
			continue;
		const bool hasValue = (i + 1 < argc) && argv[i + 1];
		auto is = [arg](const char* flag) { return std::strcmp(arg, flag) == 0; };

		if (is("-fullscreen"))        { config.fullscreen = true;  ++applied; }
		else if (is("-windowed"))     { config.fullscreen = false; ++applied; }
		else if (is("-nocenter"))     { config.center = false;     ++applied; }
		else if (is("-aspectwindow")) { config.fitAspectToWorkArea = true; ++applied; }
		else if (is("-disableNC"))    { config.disableNC = true;   ++applied; }
		else if (is("-clip")) {
			// -noclip earlier on the line already ruled confinement out.
			if (config.cursorClipAllowed)
				config.cursorClip = true;
			++applied;
		}
		else if (is("-noclip")) {
			config.cursorClip = false;
			config.cursorClipAllowed = false;
			++applied;
		}
		else if (is("-aspect") && hasValue) {
			float aspect = 0.0f;
			if (ParseAspect(argv[++i], aspect)) {
				config.aspectRatio = aspect;
				config.fitAspectToWorkArea = true;
				++applied;
			}
		}
		else if (is("-width") && hasValue) {
			config.clientWidth = std::atoi(argv[++i]);
			++applied;
		}
		else if (is("-height") && hasValue) {
			config.clientHeight = std::atoi(argv[++i]);
			++applied;
		}
		else if (is("-monitor") && hasValue) {
			int monitor = std::atoi(argv[++i]);
			if (monitor < 1)
				monitor = 1;
			config.startingMonitor = monitor;
			config.startingMonitorId.clear();
			++applied;
		}
		else if (is("-monitorid") && hasValue) {
			config.startingMonitorId = argv[++i];
			++applied;
		}
	}

	return applied;
}
