// SPDX-License-Identifier: MIT
// hello_win32.cpp - see hello_win32.h.
#include "hello_win32.h"

#include <shlobj.h>   // after win32_private.h's <windows.h>

#include "utf8conv.h"
#include "ui_platform_win32.h"
#include "win32/win32_private.h"   // win_get_window(), IWin32MessageHook; includes <windows.h>

namespace
{
    HCURSOR g_arrow = nullptr;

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

namespace hello_win32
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

    std::string DefaultFontPath()
    {
        PWSTR folder = nullptr;
        if (FAILED(SHGetKnownFolderPath(FOLDERID_Fonts, 0, nullptr, &folder)) || !folder)
            return std::string();
        std::wstring path(folder);
        CoTaskMemFree(folder);
        path += L"\\arial.ttf";
        return utf8conv::WideToUtf8(path);
    }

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

    int CursorAfterSetCursor()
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

    bool ResizeClient(int clientW, int clientH)
    {
        HWND hwnd = win_get_window();
        RECT outer{}, client{};
        if (!hwnd || !GetWindowRect(hwnd, &outer) || !GetClientRect(hwnd, &client))
            return false;
        const int frameW = (outer.right - outer.left) - client.right;
        const int frameH = (outer.bottom - outer.top) - client.bottom;
        return SetWindowPos(hwnd, nullptr, 0, 0, clientW + frameW, clientH + frameH,
                            SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
    }

    bool Minimize()
    {
        HWND hwnd = win_get_window();
        return hwnd && ShowWindow(hwnd, SW_MINIMIZE) >= 0;
    }

    bool Restore()
    {
        HWND hwnd = win_get_window();
        return hwnd && ShowWindow(hwnd, SW_RESTORE) >= 0;
    }
}
