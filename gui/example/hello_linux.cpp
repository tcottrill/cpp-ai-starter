// SPDX-License-Identifier: MIT
// hello_linux.cpp - the Linux implementation of hello_platform.h: the
// executable's folder, a font found at run time, a writable folder for the log,
// the window module's own OpenGL context (the module chooses the visual or EGL
// config and makes the context; this file asks for 4.5 before the window
// exists), a held-key table for the modifier keys, and the window operations
// the scripted checks use where the window module offers them. No OS window
// header here; the X11 calls are in hello_linux_x11.cpp.
//
// Not available on Linux, and said so rather than faked: minimizing on Wayland (a Wayland client has no
// way to minimize itself through the window module).
#include "gui_gl_loader.h"   // the generated loader; must precede any other GL header

#include "hello_platform.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>

#include <sys/stat.h>
#include <unistd.h>

#include "hello_linux_x11.h"
#include "linux/linux_private.h"
#include "sys_window.h"
#include "ui_key_mods.h"
#include "ui_platform.h"
#include "ui_platform_linux.h"
#include "window_keys.h"

namespace
{
    bool g_held[256] = {};
    UIMouseCursor g_cursor = UIMouseCursor::Arrow;   // what the gui last asked for

    bool IsFile(const std::string& path)
    {
        std::error_code ec;
        return std::filesystem::is_regular_file(std::filesystem::path(path), ec);
    }

    // Runs a fixed shell command and returns its first line (without the newline).
    std::string FirstLineOf(const char* command)
    {
        std::string out;
        FILE* pipe = popen(command, "r");
        if (!pipe)
            return out;
        char buffer[1024];
        if (std::fgets(buffer, sizeof(buffer), pipe))
        {
            out = buffer;
            while (!out.empty() && (out.back() == '\n' || out.back() == '\r'))
                out.pop_back();
        }
        pclose(pipe);
        return out;
    }

    bool EndsWith(const std::string& s, const char* suffix)
    {
        const size_t n = std::strlen(suffix);
        return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
    }

    void* GlGetProc(const char* name) { return LinuxGl_GetProcAddress(name); }

    const char* BackendName()
    {
        switch (LinuxWindow_ActiveBackend())
        {
        case LinuxBackend::X11:     return "X11";
        case LinuxBackend::Wayland: return "Wayland";
        default:                    return "unknown";
        }
    }
}

namespace hello_platform
{
    std::string ExeDir()
    {
        char buffer[4096];
        const ssize_t n = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
        if (n <= 0)
            return "./";
        std::string path(buffer, static_cast<size_t>(n));
        const size_t slash = path.find_last_of('/');
        return slash == std::string::npos ? std::string("./") : path.substr(0, slash + 1);
    }

    // The folder for the log: HELLO_GUI_DIR, else $HOME/HelloGui (the folder the
    // Flatpak bundle is allowed to write to), else the executable's folder.
    static std::string WritableDir()
    {
        std::string dir;
        if (const char* env = std::getenv("HELLO_GUI_DIR"); env && *env)
            dir = env;
        else if (const char* home = std::getenv("HOME"); home && *home)
            dir = std::string(home) + "/HelloGui";
        else
            return ExeDir();
        if (mkdir(dir.c_str(), 0755) != 0 && !std::filesystem::is_directory(std::filesystem::path(dir)))
            return ExeDir();
        if (dir.back() != '/')
            dir += '/';
        return dir;
    }

    // One log file per run, named with the start time to the millisecond, so several runs on
    // one machine (X11, Wayland, Game Mode) do not overwrite each other.
    std::string LogPath()
    {
        char stamp[32];
        timespec now{};
        clock_gettime(CLOCK_REALTIME, &now);
        struct tm local{};
        localtime_r(&now.tv_sec, &local);
        std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);
        char millis[16];
        std::snprintf(millis, sizeof(millis), "%03d", static_cast<int>(now.tv_nsec / 1000000) % 1000);
        return WritableDir() + "hello_gui-" + stamp + "-" + millis + ".log";
    }

    // Next to the executable, then where an installed copy keeps it
    // (<prefix>/bin beside <prefix>/share/hello_gui), then the source folder one
    // level above a build folder, which is the last one passed on when none exist.
    std::vector<std::string> AtlasCandidates()
    {
        const std::string exeDir = ExeDir();
        return { exeDir + "hello_atlas.png", exeDir + "../share/hello_gui/hello_atlas.png",
                 exeDir + "../hello_atlas.png" };
    }

    std::string DefaultFontPath(std::string* triedOut)
    {
        std::string tried;

        // fontconfig first: ask it for a family and accept the answer only when it
        // is that family and a .ttf file (not a fallback to another font).
        static const char* const kFamilies[] = { "DejaVu Sans", "Liberation Sans", "Noto Sans" };
        bool anyFcMatch = false;
        for (const char* family : kFamilies)
        {
            const std::string cmd = std::string("fc-match -f '%{family}|%{file}' '") + family + "' 2>/dev/null";
            const std::string line = FirstLineOf(cmd.c_str());
            if (!line.empty())
                anyFcMatch = true;
            const size_t bar = line.find('|');
            if (bar == std::string::npos)
                continue;
            const std::string got = line.substr(0, bar);
            const std::string file = line.substr(bar + 1);
            if (got.compare(0, std::strlen(family), family) == 0 && EndsWith(file, ".ttf") && IsFile(file))
            {
                if (triedOut)
                    *triedOut = "fc-match \"" + std::string(family) + "\"";
                return file;
            }
        }
        tried = anyFcMatch ? "fc-match for DejaVu Sans, Liberation Sans and Noto Sans (no TrueType file of those)"
                           : "fc-match (not found or no answer)";

        static const char* const kPaths[] = {
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
            "/usr/share/fonts/dejavu/DejaVuSans.ttf",              // Fedora, the freedesktop Flatpak runtime
            "/usr/share/fonts/TTF/DejaVuSans.ttf",                 // Arch, SteamOS
            "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
            "/usr/share/fonts/liberation/LiberationSans-Regular.ttf",
            "/usr/share/fonts/liberation-fonts/LiberationSans-Regular.ttf",
            "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/noto/NotoSans-Regular.ttf",
            "/usr/share/fonts/google-noto/NotoSans-Regular.ttf",
        };
        for (const char* path : kPaths)
        {
            tried += std::string("; ") + path;
            if (IsFile(path))
            {
                if (triedOut)
                    *triedOut = path;
                return path;
            }
        }
        if (triedOut)
            *triedOut = tried + " (pass --font=<a .ttf file>)";
        return std::string();
    }

    bool IsPlatformArg(const char* arg)
    {
        return std::strcmp(arg, "-x11") == 0 || std::strcmp(arg, "-wayland") == 0;
    }

    void SetEnvVar(const char* name, const char* value)
    {
        setenv(name, value, 1);
    }

    const char* WindowClassName() { return "io.github.tcottrill.HelloGui"; }

    void PrepareWindow(int argc, char** argv, bool wantOpenGL)
    {
        LinuxWindow_ApplyArgs(argc, argv);   // -x11, -wayland; the last one wins
        if (wantOpenGL)
        {
            // 4.5 and the core profile, the same as on Windows: the gui module's OpenGL
            // shaders are "#version 450 core". 24-bit depth and 8-bit stencil are the
            // request's defaults.
            LinuxGlRequest request;
            request.major = 4;
            request.minor = 5;
            request.coreProfile = true;
            LinuxWindow_RequestGl(request);
        }
    }

    std::string DescribeWindowSystem()
    {
        const char* session = std::getenv("XDG_SESSION_TYPE");
        const char* desktop = std::getenv("XDG_CURRENT_DESKTOP");
        const char* wayland = std::getenv("WAYLAND_DISPLAY");
        const char* display = std::getenv("DISPLAY");
        char text[400];
        std::snprintf(text, sizeof(text), "%s backend (XDG_SESSION_TYPE=%s, XDG_CURRENT_DESKTOP=%s, WAYLAND_DISPLAY=%s, DISPLAY=%s)",
                      BackendName(), session ? session : "", desktop ? desktop : "", wayland ? wayland : "", display ? display : "");
        return text;
    }

    void InstallPlatform()
    {
        // The window module's clipboard and cursor shapes. The module shows
        // the last shape of a frame at its next PumpEvents.
        UIPlatformLinux_Install([](UIMouseCursor cursor) {
            g_cursor = cursor;
            PointerShape shape = PointerShape::Arrow;
            switch (cursor)
            {
            case UIMouseCursor::Arrow:      break;
            case UIMouseCursor::TextBeam:   shape = PointerShape::TextBeam; break;
            case UIMouseCursor::ResizeH:    shape = PointerShape::ResizeH; break;
            case UIMouseCursor::ResizeV:    shape = PointerShape::ResizeV; break;
            case UIMouseCursor::Move:       shape = PointerShape::Move; break;
            case UIMouseCursor::ResizeNWSE: shape = PointerShape::ResizeNWSE; break;
            case UIMouseCursor::ResizeNESW: shape = PointerShape::ResizeNESW; break;
            }
            GetSystemWindow().SetCursorShape(shape);
        },
        [](std::string& utf8) { return GetSystemWindow().GetClipboardText(utf8); },
        [](const std::string& utf8) { return GetSystemWindow().SetClipboardText(utf8); });
    }

    void RemovePlatform() { UIPlatformLinux_Install(); }   // no cursor calls after the window is gone

    // ---- keyboard ----------------------------------------------------------------
    void NoteKey(uint32_t key, bool down)
    {
        if (key < sizeof(g_held) / sizeof(g_held[0]))
            g_held[key] = down;
    }

    void ClearKeys()
    {
        std::memset(g_held, 0, sizeof(g_held));
    }

    uint32_t KeyMods()
    {
        uint32_t mods = 0;
        if (g_held[WKEY_SHIFT] || g_held[WKEY_LSHIFT] || g_held[WKEY_RSHIFT])       mods |= UI_KEYMOD_SHIFT;
        if (g_held[WKEY_CONTROL] || g_held[WKEY_LCONTROL] || g_held[WKEY_RCONTROL]) mods |= UI_KEYMOD_CTRL;
        if (g_held[WKEY_MENU] || g_held[WKEY_LMENU] || g_held[WKEY_RMENU])          mods |= UI_KEYMOD_ALT;
        return mods;
    }

    bool EscapeQuits() { return true; }

    // ---- OpenGL ------------------------------------------------------------------
    bool CreateGlContext(ISystemWindow&, GlContextInfo& info)
    {
        if (!LinuxGl_CreateContext())
        {
            info.error = "OpenGL: the window module could not make an OpenGL 4.5 core context (its own log line says why)";
            return false;
        }
        if (!aaegl_load(&GlGetProc))
        {
            info.error = "OpenGL: the context gave no GL_VERSION string";
            return false;
        }

        // The window module offers no way to ask for an sRGB-capable default
        // framebuffer, so what it chose is only asked here, from the context.
        GLint encoding = 0;
        if (aaegl_major > 4 || (aaegl_major == 4 && aaegl_minor >= 5))
            glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_BACK_LEFT,
                                                  GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING, &encoding);
        info.srgbCapable = encoding == static_cast<GLint>(GL_SRGB);
        info.detail = std::string("window module context on ") + BackendName() +
                      ", back buffer colour encoding " + (info.srgbCapable ? "sRGB" : "linear");
        return true;
    }

    void SetSwapInterval(int interval)
    {
        LinuxGl_SetSwapInterval(interval);
    }

    void DestroyGlContext()
    {
        LinuxGl_DestroyContext();
    }

    // ---- scripted checks ---------------------------------------------------------
    // What the gui last asked the window module for. What the compositor then shows is
    // not readable on Wayland; the window module's own X11 test reads it from the server.
    int CursorAfterSetCursor(std::string*)
    {
        return g_cursor == UIMouseCursor::Arrow ? 1 : g_cursor == UIMouseCursor::TextBeam ? 2 : 0;
    }

    WindowOp ResizeClient(int clientW, int clientH, std::string* reasonOut)
    {
        if (LinuxWindow_RequestClientSize(clientW, clientH))
            return WindowOp::Done;
        if (reasonOut)
            *reasonOut = "LinuxWindow_RequestClientSize refused the request";
        return WindowOp::Refused;
    }

    // The window manager or compositor places the window and limits its size.
    WindowOp GrowToStartSize(int clientW, int clientH, std::string* reasonOut)
    {
        return ResizeClient(clientW, clientH, reasonOut);
    }

    WindowOp Minimize(std::string* reasonOut)
    {
        if (LinuxWindow_ActiveBackend() != LinuxBackend::X11)
        {
            if (reasonOut)
                *reasonOut = "a Wayland client cannot minimize itself through the window module";
            return WindowOp::Unsupported;
        }
        if (hello_linux_x11::Iconify(LinuxWindow_X11Display(), LinuxWindow_X11Window()))
            return WindowOp::Done;
        if (reasonOut)
            *reasonOut = "the iconify request could not be sent to the X server";
        return WindowOp::Refused;
    }

    WindowOp Restore(std::string* reasonOut)
    {
        if (LinuxWindow_ActiveBackend() != LinuxBackend::X11)
        {
            if (reasonOut)
                *reasonOut = "a Wayland client cannot minimize itself, so there is nothing to restore";
            return WindowOp::Unsupported;
        }
        if (hello_linux_x11::Restore(LinuxWindow_X11Display(), LinuxWindow_X11Window()))
            return WindowOp::Done;
        if (reasonOut)
            *reasonOut = "the restore request could not be sent to the X server";
        return WindowOp::Refused;
    }

    double ResizeWaitSeconds() { return 3.0; }

    double MinimizeWaitSeconds() { return 2.0; }
}
