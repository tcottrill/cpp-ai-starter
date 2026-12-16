// SPDX-License-Identifier: MIT
// hello_platform.h - the one interface between hello_gui's portable parts and
// the operating system. Each platform has one implementation file
// (hello_win32.cpp, hello_linux.cpp); everything else in the example is shared
// and includes no OS or window-system header.
//
// What is behind it: where things are on disk, the default font, the extra
// command-line words the window system owns, creating the OpenGL context and
// choosing an sRGB-capable default framebuffer, the modifier keys, the cursor,
// and the window operations the scripted checks use (resize, minimize,
// restore), which the window module has no call for on Windows and has only
// partly on Linux.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

class ISystemWindow;

namespace hello_platform
{
    // ---- disk ------------------------------------------------------------------
    // Folder of the running executable, UTF-8, with a trailing separator.
    std::string ExeDir();

    // The log file: this program's log goes to the console and here.
    std::string LogPath();

    // Where hello_atlas.png may be, best first. The last entry is the one
    // passed on when none exists, so the texture loader names the missing file.
    std::vector<std::string> AtlasCandidates();

    // A TrueType file for the default font, or an empty string. When it is empty
    // (or the file is missing), triedOut says what was looked at, for one error line.
    std::string DefaultFontPath(std::string* triedOut);

    // ---- command line and start-up ----------------------------------------------
    // True for a command-line word the platform's window system owns (Linux:
    // -x11 and -wayland). ParseArgs accepts it and ignores it.
    bool IsPlatformArg(const char* arg);

    // Sets an environment variable for this process.
    void SetEnvVar(const char* name, const char* value);

    // Before the window is created: the platform's own flags from argv and, when
    // the OpenGL backend will be used, whatever the window must be told first
    // (Linux: the OpenGL request).
    void PrepareWindow(int argc, char** argv, bool wantOpenGL);

    // The window's class name: the Win32 class, and on Linux the X11 WM_CLASS and
    // the Wayland app id (it must match the .desktop file name).
    const char* WindowClassName();

    // After the window exists: one line saying which window system it is on.
    std::string DescribeWindowSystem();

    // After the window exists: clipboard, cursor shapes, the cursor message hook.
    void InstallPlatform();
    void RemovePlatform();

    // ---- keyboard ---------------------------------------------------------------
    // Every key the window reports, before the program acts on it: lets a
    // platform keep its own held-key table (Linux has no GetKeyState).
    void NoteKey(uint32_t windowKey, bool down);

    // The window lost the focus: forget every key held (the program's own table, where a
    // platform has one). Windows reads the modifiers from the OS, so it has nothing to clear.
    void ClearKeys();

    // The modifier keys held now, UI_KEYMOD_* bits (ui_key_mods.h).
    uint32_t KeyMods();

    // True when Escape with nothing to close should end the program (Linux: a
    // desktop in Game Mode has no title bar and no Alt+F4). Windows: false.
    bool EscapeQuits();

    // ---- OpenGL -----------------------------------------------------------------
    struct GlContextInfo
    {
        bool        srgbCapable = false;   // the default framebuffer is sRGB-capable
        std::string detail;                // how the framebuffer was chosen, for the log
        std::string error;                 // set when creation failed: one line
    };

    // Makes an OpenGL 4.5 context for the window (Windows: core, debug; Linux: core, see
    // hello_linux.cpp), current on this thread, and
    // loads the generated loader (aae_gl) for it. False and info.error when it
    // cannot be done.
    bool CreateGlContext(ISystemWindow& window, GlContextInfo& info);
    void SetSwapInterval(int interval);
    void DestroyGlContext();

    // ---- scripted checks only ----------------------------------------------------
    // What a platform did with a window operation. Unsupported is not a failure:
    // the script prints a SKIP line with the reason and does not count as passed.
    enum class WindowOp { Done, Refused, Unsupported };

    WindowOp ResizeClient(int clientW, int clientH, std::string* reasonOut);

    // The same for the window's first size, which depends on the DPI scale of the monitor
    // it opened on: no larger than that monitor's work area, and centred where the platform
    // lets a program place its window.
    WindowOp GrowToStartSize(int clientW, int clientH, std::string* reasonOut);

    // How long after ResizeClient() the window may still have its old size
    // before it is taken to have refused: 0 on Windows (SetWindowPos is
    // synchronous); on Linux the resize is a request that the window manager or
    // compositor answers later, as OnResize.
    double ResizeWaitSeconds();
    WindowOp Minimize(std::string* reasonOut);
    WindowOp Restore(std::string* reasonOut);

    // How long after Minimize() the window may still report minimized = false
    // before the platform is taken to have ignored the request: 0 on Windows
    // (the state is there at once); on Linux the window manager's own time.
    double MinimizeWaitSeconds();

    // Sends the window the message the OS sends when the pointer moves over
    // its client area, and says which cursor is current after it: 1 arrow,
    // 2 text beam, 0 anything else, -1 this platform has no cursor shapes
    // (the check is skipped, with the reason in reasonOut).
    int CursorAfterSetCursor(std::string* reasonOut);
}
