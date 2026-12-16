// SPDX-License-Identifier: MIT
// hello_win32.cpp - the Windows implementation of hello_platform.h: the
// executable's folder, Arial from the fonts folder, WGL (an sRGB-capable pixel
// format and a 4.5 core debug context), the Win32 platform and cursor hook, and
// the window operations the scripted checks use.
#include "gui_gl_loader.h"   // the generated loader; must precede any other GL header
#include "aae_wgl.h"

#include "hello_platform.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>

#include <shlobj.h>   // after win32_private.h's <windows.h>

#include "monitor_select.h"
#include "sys_window.h"
#include "ui_key_mods.h"
#include "ui_platform_win32.h"
#include "utf8conv.h"
#include "win32/win32_private.h"   // win_get_window(), IWin32MessageHook; includes <windows.h>

namespace
{
    HCURSOR g_arrow = nullptr;
    HDC     g_hdc = nullptr;
    HGLRC   g_hglrc = nullptr;
    bool    g_haveSwapInterval = false;

    // The window module offers a hook for messages its contract has no event
    // for. WM_SETCURSOR is one: over the client area the cursor shape is the
    // one the gui module chose this frame; elsewhere the system decides.
    class CursorHook final : public IWin32MessageHook
    {
    public:
        bool OnMessage(HWND, UINT msg, WPARAM, LPARAM lParam, LRESULT* result) override
        {
            if (msg == WM_SETCURSOR && LOWORD(lParam) == HTCLIENT)
            {
                SetCursor(UIPlatformWin32_Cursor(g_arrow));
                *result = TRUE;
                return true;
            }
            return false;
        }
    };

    CursorHook g_hook;
}

namespace hello_platform
{
    std::string ExeDir()
    {
        wchar_t buffer[MAX_PATH * 4];
        const DWORD n = GetModuleFileNameW(nullptr, buffer, static_cast<DWORD>(sizeof(buffer) / sizeof(buffer[0])));
        std::wstring path(buffer, n);
        const size_t slash = path.find_last_of(L"\\/");
        if (slash != std::wstring::npos)
            path.resize(slash + 1);
        return utf8conv::WideToUtf8(path);
    }

    std::string LogPath()
    {
        return ExeDir() + "hello_gui.log";
    }

    // The atlas lives beside the sources; look next to the executable first (a
    // copy there wins), then one folder up (the build folder is inside the
    // source folder).
    std::vector<std::string> AtlasCandidates()
    {
        const std::string exeDir = ExeDir();
        return { exeDir + "hello_atlas.png", exeDir + "..\\hello_atlas.png" };
    }

    // arial.ttf in the system fonts folder (asked of the OS).
    std::string DefaultFontPath(std::string* triedOut)
    {
        PWSTR folder = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_Fonts, 0, nullptr, &folder)) || !folder)
        {
            if (triedOut)
                *triedOut = "arial.ttf in the Windows fonts folder (the folder could not be found)";
            return std::string();
        }
        std::wstring path(folder);
        CoTaskMemFree(folder);
        path += L"\\arial.ttf";
        const std::string utf8 = utf8conv::WideToUtf8(path);
        if (triedOut)
            *triedOut = utf8;
        return utf8;
    }

    bool IsPlatformArg(const char*) { return false; }

    void SetEnvVar(const char* name, const char* value)
    {
        _putenv_s(name, value);
    }

    const char* WindowClassName() { return "HelloGui"; }

    void PrepareWindow(int, char**, bool) {}

    std::string DescribeWindowSystem() { return std::string(); }

    void InstallPlatform()
    {
        g_arrow = LoadCursorW(nullptr, IDC_ARROW);
        UIPlatformWin32_Install(win_get_window(), g_arrow);
        Win32Window_SetMessageHook(&g_hook);
    }

    void RemovePlatform()
    {
        Win32Window_SetMessageHook(nullptr);
        UIPlatformWin32_Shutdown();
    }

    void NoteKey(uint32_t, bool) {}

    void ClearKeys() {}   // modifiers come from GetKeyState, not from a table

    uint32_t KeyMods() { return UIPlatformWin32_KeyMods(); }

    bool EscapeQuits() { return false; }

    // ---- OpenGL ------------------------------------------------------------------
    bool CreateGlContext(ISystemWindow& window, GlContextInfo& info)
    {
        HWND hwnd = static_cast<HWND>(window.NativeHandle());
        g_hdc = GetDC(hwnd);   // the class owns its DC, so this is the one DC
        if (!g_hdc)
        {
            info.error = "OpenGL: no device context for the window";
            return false;
        }

        // The WGL extension functions can only be fetched with a context
        // current, and a window's pixel format can be set only once. So a
        // throwaway window (a built-in "STATIC" control, no window procedure of
        // ours) carries a legacy context that is used to look the functions up.
        HWND dummy = CreateWindowExA(0, "STATIC", "gl probe", WS_OVERLAPPED, 0, 0, 16, 16,
                                     nullptr, nullptr, GetModuleHandleA(nullptr), nullptr);
        if (!dummy)
        {
            info.error = "OpenGL: cannot create the probe window";
            return false;
        }
        HDC dummyDc = GetDC(dummy);
        PIXELFORMATDESCRIPTOR legacy{};
        legacy.nSize = sizeof(legacy);
        legacy.nVersion = 1;
        legacy.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        legacy.iPixelType = PFD_TYPE_RGBA;
        legacy.cColorBits = 32;
        legacy.cAlphaBits = 8;
        legacy.iLayerType = PFD_MAIN_PLANE;
        const int legacyFormat = ChoosePixelFormat(dummyDc, &legacy);
        HGLRC probe = nullptr;
        if (legacyFormat != 0 && SetPixelFormat(dummyDc, legacyFormat, &legacy))
            probe = wglCreateContext(dummyDc);
        if (probe && wglMakeCurrent(dummyDc, probe))
            aaewgl_load(dummyDc);
        const bool haveArb = wglChoosePixelFormatARB != nullptr && wglCreateContextAttribsARB != nullptr;
        // The ARB and EXT names of this extension share one attribute value
        // (0x20A9); some drivers list only the EXT name.
        const bool haveSrgb = haveArb && (aaewgl_has_extension("WGL_ARB_framebuffer_sRGB") ||
                                          aaewgl_has_extension("WGL_EXT_framebuffer_sRGB"));
        int format = 0;
        if (haveArb)
        {
            const int attribs[] = {
                WGL_DRAW_TO_WINDOW_ARB, 1, WGL_SUPPORT_OPENGL_ARB, 1, WGL_DOUBLE_BUFFER_ARB, 1,
                WGL_ACCELERATION_ARB, WGL_FULL_ACCELERATION_ARB,
                WGL_PIXEL_TYPE_ARB, WGL_TYPE_RGBA_ARB, WGL_COLOR_BITS_ARB, 32, WGL_ALPHA_BITS_ARB, 8,
                haveSrgb ? WGL_FRAMEBUFFER_SRGB_CAPABLE_ARB : 0, haveSrgb ? 1 : 0,
                0 };
            UINT count = 0;
            if (!wglChoosePixelFormatARB(dummyDc, attribs, nullptr, 1, &format, &count) || count == 0)
                format = 0;
        }
        wglMakeCurrent(nullptr, nullptr);
        if (probe)
            wglDeleteContext(probe);
        ReleaseDC(dummy, dummyDc);
        DestroyWindow(dummy);

        if (!haveArb || format == 0)
        {
            info.error = "OpenGL: WGL_ARB_pixel_format / WGL_ARB_create_context are not available";
            return false;
        }
        PIXELFORMATDESCRIPTOR chosen{};
        DescribePixelFormat(g_hdc, format, sizeof(chosen), &chosen);
        if (!SetPixelFormat(g_hdc, format, &chosen))
        {
            info.error = "OpenGL: SetPixelFormat failed (error " + std::to_string(GetLastError()) + ")";
            return false;
        }

        const int contextAttribs[] = {
            WGL_CONTEXT_MAJOR_VERSION_ARB, 4, WGL_CONTEXT_MINOR_VERSION_ARB, 5,
            WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
            WGL_CONTEXT_FLAGS_ARB, WGL_CONTEXT_DEBUG_BIT_ARB,
            0 };
        g_hglrc = wglCreateContextAttribsARB(g_hdc, nullptr, contextAttribs);
        if (!g_hglrc || !wglMakeCurrent(g_hdc, g_hglrc))
        {
            info.error = "OpenGL: cannot make an OpenGL 4.5 core context (error " + std::to_string(GetLastError()) + ")";
            return false;
        }
        aaegl_load_default();
        g_haveSwapInterval = wglSwapIntervalEXT != nullptr;
        info.srgbCapable = haveSrgb;
        info.detail = haveSrgb ? "WGL pixel format with WGL_FRAMEBUFFER_SRGB_CAPABLE" : "WGL pixel format without sRGB";
        return true;
    }

    void SetSwapInterval(int interval)
    {
        if (g_haveSwapInterval)
            wglSwapIntervalEXT(interval);
    }

    void DestroyGlContext()
    {
        if (g_hglrc == nullptr)
            return;
        wglMakeCurrent(nullptr, nullptr);
        wglDeleteContext(g_hglrc);
        g_hglrc = nullptr;
    }

    // ---- scripted checks ---------------------------------------------------------
    int CursorAfterSetCursor(std::string*)
    {
        HWND hwnd = win_get_window();
        if (!hwnd)
            return 0;
        SendMessageW(hwnd, WM_SETCURSOR, reinterpret_cast<WPARAM>(hwnd), MAKELPARAM(HTCLIENT, WM_MOUSEMOVE));
        const HCURSOR now = GetCursor();
        if (now == LoadCursorW(nullptr, IDC_ARROW)) return 1;
        if (now == LoadCursorW(nullptr, IDC_IBEAM)) return 2;
        return 0;
    }

    WindowOp ResizeClient(int clientW, int clientH, std::string* reasonOut)
    {
        HWND hwnd = win_get_window();
        RECT outer{}, client{};
        if (!hwnd || !GetWindowRect(hwnd, &outer) || !GetClientRect(hwnd, &client))
        {
            if (reasonOut)
                *reasonOut = "the window rectangle could not be read";
            return WindowOp::Refused;
        }
        const int frameW = (outer.right - outer.left) - client.right;
        const int frameH = (outer.bottom - outer.top) - client.bottom;
        if (SetWindowPos(hwnd, nullptr, 0, 0, clientW + frameW, clientH + frameH,
                         SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) == FALSE)
        {
            if (reasonOut)
                *reasonOut = "SetWindowPos failed";
            return WindowOp::Refused;
        }
        return WindowOp::Done;
    }

    WindowOp GrowToStartSize(int clientW, int clientH, std::string* reasonOut)
    {
        HWND hwnd = win_get_window();
        RECT outer{}, client{};
        if (!hwnd || !GetWindowRect(hwnd, &outer) || !GetClientRect(hwnd, &client))
        {
            if (reasonOut)
                *reasonOut = "the window rectangle could not be read";
            return WindowOp::Refused;
        }
        const monsel::MonitorDesc monitor = monsel::FromWindow(hwnd);
        const int workW = monitor.workRect.right - monitor.workRect.left;
        const int workH = monitor.workRect.bottom - monitor.workRect.top;
        const int w = (std::min)(clientW + static_cast<int>((outer.right - outer.left) - client.right), workW);
        const int h = (std::min)(clientH + static_cast<int>((outer.bottom - outer.top) - client.bottom), workH);
        const RECT r = monsel::CenterInWorkArea(w, h, monitor);
        if (SetWindowPos(hwnd, nullptr, r.left, r.top, w, h, SWP_NOZORDER | SWP_NOACTIVATE) == FALSE)
        {
            if (reasonOut)
                *reasonOut = "SetWindowPos failed";
            return WindowOp::Refused;
        }
        return WindowOp::Done;
    }

    WindowOp Minimize(std::string* reasonOut)
    {
        HWND hwnd = win_get_window();
        if (hwnd && ShowWindow(hwnd, SW_MINIMIZE) >= 0)
            return WindowOp::Done;
        if (reasonOut)
            *reasonOut = "ShowWindow failed";
        return WindowOp::Refused;
    }

    WindowOp Restore(std::string* reasonOut)
    {
        HWND hwnd = win_get_window();
        if (hwnd && ShowWindow(hwnd, SW_RESTORE) >= 0)
            return WindowOp::Done;
        if (reasonOut)
            *reasonOut = "ShowWindow failed";
        return WindowOp::Refused;
    }

    double ResizeWaitSeconds() { return 0.0; }

    double MinimizeWaitSeconds() { return 0.0; }
}
