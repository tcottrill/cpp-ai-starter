// SPDX-License-Identifier: MIT
// hello_win32.h - the few Windows-only pieces of hello_gui, kept out of the
// portable parts: where things are on disk, the cursor and the window
// operations the scripted checks use.
#pragma once

#include <string>

namespace hello_win32
{
    // Folder of the running executable, UTF-8, with a trailing backslash.
    std::string ExeDir();

    // arial.ttf in the system fonts folder (asked of the OS), or empty.
    std::string DefaultFontPath();

    // Installs the gui module's Win32 platform (clipboard, double-click time,
    // cursor shapes) and the window module's message hook that answers
    // WM_SETCURSOR for the client area. After the window exists.
    void InstallPlatform();
    void RemovePlatform();

    // Scripted checks only. Sends the window a WM_SETCURSOR for its client area, as
    // the OS does when the pointer moves, and says which cursor is current after
    // it: 1 arrow, 2 text beam, 0 anything else.
    int CursorAfterSetCursor();

    // Scripted checks only. These act on the window the window module made;
    // the module has no call for them. Each returns false when the OS refused.
    bool ResizeClient(int clientW, int clientH);
    bool Minimize();
    bool Restore();
}
