#pragma once
// ===========================================================================
// linux_log.h - log macros for the Linux backends. They end in the callback
// set with Window_SetLogCallback (sys_window.h). Levels: 0 info, 1 warning,
// 2 error, the same numbers the Win32 backend uses.
// ===========================================================================

// printf-style; defined in linux_backend.cpp. Silent without a callback.
void Linux_Log(int level, const char* fmt, ...)
#if defined(__GNUC__)
	__attribute__((format(printf, 2, 3)))
#endif
	;

#define WLOG_INFO(...)  Linux_Log(0, __VA_ARGS__)
#define WLOG_WARN(...)  Linux_Log(1, __VA_ARGS__)
#define WLOG_ERROR(...) Linux_Log(2, __VA_ARGS__)
