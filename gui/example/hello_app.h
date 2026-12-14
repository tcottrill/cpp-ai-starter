// SPDX-License-Identifier: MIT
// hello_app.h - the portable program: arguments in, exit code out. Each
// platform's entry file (hello_main_win32.cpp, hello_main_linux.cpp) turns its
// own command line into UTF-8 argc/argv and calls this.
#pragma once

// Returns the process exit code: 0 passed or ran, 1 failed, 2 bad arguments,
// 3 the Vulkan validation layer was requested and is not installed, 77 a
// script the platform cannot run (a SKIP).
int HelloAppMain(int argc, char** argv);
