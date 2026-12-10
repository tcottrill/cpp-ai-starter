//==========================================================================
// Original AAE code copyright (C) 2025/2026 Tim Cottrill, released under
// the MIT License. See the LICENSE file for full details.
//==========================================================================
// joy_log.cpp -- see joy_log.h.

#include "joy_log.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>

namespace {
std::atomic<JoystickLogCallback> g_logCallback{ nullptr };
}

void joystick_set_log_callback(JoystickLogCallback callback)
{
	g_logCallback.store(callback, std::memory_order_relaxed);
}

void joy_log_message(int level, const char* format, ...)
{
	const JoystickLogCallback callback = g_logCallback.load(std::memory_order_relaxed);
	if (!callback || !format)
		return;

	char buffer[1024];
	va_list args;
	va_start(args, format);
	const int n = vsnprintf(buffer, sizeof(buffer), format, args);
	va_end(args);
	if (n < 0)
		return;
	buffer[sizeof(buffer) - 1] = '\0';   // vsnprintf terminates; belt and braces
	callback(level, buffer);
}
