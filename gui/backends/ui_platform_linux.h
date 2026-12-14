// SPDX-License-Identifier: MIT
// ui_platform_linux.h
//
// Platform backend for Linux. It includes no OS header and is plain C++17, so
// it compiles anywhere (the module's Windows test run compiles it too).
//
// What it gives: the portable behaviour of UIPlatform and nothing more. The
// clipboard is in memory (copy and paste work inside the program only), the
// mouse cursor is not changed, and the double-click time is 0.5 seconds.
//
// What it does not give: the system clipboard and the cursor shapes. The
// shared window module has no calls for either yet; when it has, this file is
// where they are wired in.
//
// UIPlatformLinux_Install() installs that platform through UIPlatform_Set. It
// is a named call so a host's start-up reads the same on each system
// (UIPlatformWin32_Install on Windows, this on Linux). It REPLACES any
// platform installed before it (it is UIPlatform_Set(nullptr)), so call it
// first, or not at all when the host installs its own UIPlatform. Nothing
// needs to be shut down. Calling it again resets the platform to the default
// (the in-memory clipboard text is kept) and drops anything installed in between.
//
// ASCII-only comments.

#pragma once

void UIPlatformLinux_Install();
