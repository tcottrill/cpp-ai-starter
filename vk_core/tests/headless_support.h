// SPDX-License-Identifier: MIT
// headless_support.h - the harness headless_tests.cpp shares with the
// headless test files beside it (headless_device_tests.cpp). The definitions
// are in headless_tests.cpp, which also owns main.
//
// microtest.h keeps its check counters per translation unit, so each other
// file returns its own through a Run function and main adds them up.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "vk_core.h"

struct LogLine { int level; std::string text; };
extern std::vector<LogLine> g_log;   // every module log line since the last clear

bool LogHas(int level, const char* needle);
bool LogHasLevel(int level);
// The harness's log callback (VK_SetLogCallback); a test that installs its
// own forwards to it and puts it back.
void CaptureLog(int level, const char* message);
// Sets (or, with null, removes) an environment variable of this process.
void SetEnv(const char* name, const char* value);
// A headless VkInitInfo with --validation applied.
VkInitInfo HeadlessInfo();
// Flushes deferred objects, checks VMA holds no allocation, shuts down and
// adds the validation tally.
void Shutdown(VkContext& ctx);

// headless_device_tests.cpp: runs its tests, then adds its check and failure
// counts to the two counters.
void RunDeviceTests(int& checks, int& failures);
