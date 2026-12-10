//==========================================================================
// Original AAE code copyright (C) 2025/2026 Tim Cottrill, released under
// the MIT License. See the LICENSE file for full details.
//==========================================================================
// joy_log.h -- INTERNAL logging for the joystick library.
//
// printf-style macros that format into a bounded buffer and hand the text to
// the callback installed with joystick_set_log_callback() (joystick.h). With
// no callback set they do nothing. Not part of the public API: hosts include
// joystick.h only.
//==========================================================================
#pragma once

#include "joystick.h"

#if defined(__GNUC__) || defined(__clang__)
#define JOY_LOG_PRINTF_CHECK __attribute__((format(printf, 2, 3)))
#else
#define JOY_LOG_PRINTF_CHECK
#endif

// level: 0 info, 1 warning, 2 error. Thread-safe against
// joystick_set_log_callback() (the callback pointer is atomic).
void joy_log_message(int level, const char* format, ...) JOY_LOG_PRINTF_CHECK;

#define JOY_LOG_INFO(...)   joy_log_message(0, __VA_ARGS__)
#define JOY_LOG_WARN(...)   joy_log_message(1, __VA_ARGS__)
#define JOY_LOG_ERROR(...)  joy_log_message(2, __VA_ARGS__)
