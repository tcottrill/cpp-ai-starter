// ===========================================================================
// linux_example_main.cpp - the smallest Linux program on the window module:
// main, create, loop, destroy. Built to prove the pieces fit; not run by the
// tests. The README points here.
//
// Press Escape or close the window to quit. With -x11 or -wayland the display
// backend is forced; without either the module chooses.
// ===========================================================================
#include <chrono>
#include <cstdio>
#include <thread>

#include "linux/linux_private.h"
#include "sys_window.h"
#include "window_keys.h"

namespace {

// The module's log lines (level 0 info, 1 warning, 2 error) go to stderr.
void LogToStderr(int level, const char* message)
{
	static const char* const kNames[] = { "info", "warn", "error" };
	const char* name = (level >= 0 && level <= 2) ? kNames[level] : "log";
	std::fprintf(stderr, "[window %s] %s\n", name, message);
}

// Quits on Escape. Every other IWindowEvents method keeps its empty default.
class ExampleEvents : public IWindowEvents {
public:
	bool OnKeyDown(uint32_t nativeKey, bool repeat) override
	{
		(void)repeat;
		if (nativeKey == WKEY_ESCAPE) {
			GetSystemWindow().RequestQuit(0);
			return true;
		}
		return false;
	}
};

} // namespace

int main(int argc, char** argv)
{
	Window_SetLogCallback(LogToStderr);   // before anything else, so the first lines are seen

	// -x11 / -wayland, last one wins. Without either, the module picks.
	LinuxWindow_ApplyArgs(argc, argv);

	WindowConfig config;
	config.title = "Window module example";
	config.nativeClassName = "window-module-example";   // X11 WM_CLASS and Wayland app id
	config.clientWidth = 1280;                           // physical pixels
	config.clientHeight = 720;

	ExampleEvents events;
	ISystemWindow& window = GetSystemWindow();
	if (!window.Create(config, &events)) {
		std::fprintf(stderr, "window creation failed\n");
		return 1;
	}

	while (window.PumpEvents()) {
		// One frame of the program goes here. This example draws nothing, so it
		// sleeps instead of spinning.
		std::this_thread::sleep_for(std::chrono::milliseconds(16));
	}

	const int exitCode = window.ExitCode();   // read before Destroy
	window.Destroy();
	return exitCode;
}
