// SPDX-License-Identifier: MIT
// ui_platform_linux.h
//
// Platform backend for Linux. It includes no OS header and is plain C++17, so
// it compiles anywhere (the module's Windows test run compiles it too).
//
// What it gives: the portable behaviour of UIPlatform, with the clipboard and the
// mouse cursor passed on to functions of the host. The
// double-click time is 0.5 seconds, and the mouse cursor is changed through the
// function the host gives (none: it is not changed).
//
// setCursor is called several times a frame (the arrow first, then what the
// widget under the pointer wants), so it must only note the shape and show the
// last one once per frame. The shared window module's SetCursorShape does that;
// example/hello_linux.cpp has the mapping. This file names no window module.
//
// UIPlatformLinux_Install() installs that platform through UIPlatform_Set. It
// is a named call so a host's start-up reads the same on each system
// (UIPlatformWin32_Install on Windows, this on Linux). It REPLACES any
// platform installed before it, so call it
// first, or not at all when the host installs its own UIPlatform. Nothing
// needs to be shut down. Calling it again resets the platform to the default
// (the in-memory clipboard text is kept) and drops anything installed in between.
//
// ASCII-only comments.

#pragma once

#include "ui_platform.h"

// getClipboard and setClipboard reach the system clipboard (the shared window
// module's GetClipboardText and SetClipboardText); without them copy and paste
// work inside the program only.
void UIPlatformLinux_Install(void (*setCursor)(UIMouseCursor) = nullptr,
    bool (*getClipboard)(std::string& utf8) = nullptr,
    bool (*setClipboard)(const std::string& utf8) = nullptr);
