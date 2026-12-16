// SPDX-License-Identifier: MIT
#include "ui_platform_win32.h"
#include "ui_platform.h"
#include "ui_key_mods.h"
#include <Windows.h>
#include "utf8conv.h"   // the shared utf8conv module's header
#include <cstring>

namespace
{
    HWND uiWindow = nullptr;
    HCURSOR fallbackCursor = nullptr;
    UIMouseCursor requestedCursor = UIMouseCursor::Arrow;

    class ClipboardScope
    {
    public:
        bool open = OpenClipboard(uiWindow) != FALSE;
        ~ClipboardScope()
        {
            if (open)
                CloseClipboard();
        }
    };

    class Win32Platform final : public UIPlatform
    {
    public:
        bool GetClipboardText(std::string& utf8) override
        {
            ClipboardScope clipboard;
            if (!clipboard.open)
                return false;
            HANDLE data = GetClipboardData(CF_UNICODETEXT);
            if (!data)
                return false;
            const auto* text = static_cast<const wchar_t*>(GlobalLock(data));
            if (!text)
                return false;
            bool success = false;
            try
            {
                const size_t capacity = GlobalSize(data) / sizeof(wchar_t);
                size_t length = 0;
                while (length < capacity && text[length])
                    ++length;
                if (length < capacity)
                {
                    utf8 = utf8conv::WideToUtf8(std::wstring(text, length));
                    success = true;
                }
            }
            catch (const std::exception&)
            {
            }
            GlobalUnlock(data);
            return success;
        }

        bool SetClipboardText(const std::string& utf8) override
        {
            std::wstring text;
            try
            {
                text = utf8conv::Utf8ToWide(utf8);
            }
            catch (const std::exception&)
            {
                return false;
            }
            const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
            HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, bytes);
            if (!data)
                return false;
            void* dest = GlobalLock(data);
            if (!dest)
            {
                GlobalFree(data);
                return false;
            }
            std::memcpy(dest, text.c_str(), bytes);
            GlobalUnlock(data);
            ClipboardScope clipboard;
            if (!clipboard.open || !EmptyClipboard() || !SetClipboardData(CF_UNICODETEXT, data))
            {
                GlobalFree(data);
                return false;
            }
            // Windows owns data after SetClipboardData succeeds.
            return true;
        }

        void SetMouseCursor(UIMouseCursor cursor) override
        {
            requestedCursor = cursor;
            POINT point{};
            RECT client{};
            if (GetCursorPos(&point) && WindowFromPoint(point) == uiWindow &&
                ScreenToClient(uiWindow, &point) && GetClientRect(uiWindow, &client) &&
                PtInRect(&client, point))
                ::SetCursor(UIPlatformWin32_Cursor(fallbackCursor));
        }
        float DoubleClickSeconds() override
        {
            return GetDoubleClickTime() / 1000.0f;
        }
    } platform;
}

uint32_t UIPlatformWin32_KeyMods()
{
    uint32_t modifiers = 0;
    if (GetKeyState(VK_SHIFT) & 0x8000)
        modifiers |= UI_KEYMOD_SHIFT;
    if (GetKeyState(VK_CONTROL) & 0x8000)
        modifiers |= UI_KEYMOD_CTRL;
    if (GetKeyState(VK_MENU) & 0x8000)
        modifiers |= UI_KEYMOD_ALT;
    return modifiers;
}

HCURSOR UIPlatformWin32_Cursor(HCURSOR gameCursor)
{
    switch (requestedCursor)
    {
    case UIMouseCursor::TextBeam:
        return LoadCursor(nullptr, IDC_IBEAM);
    case UIMouseCursor::ResizeH:
        return LoadCursor(nullptr, IDC_SIZEWE);
    case UIMouseCursor::ResizeV:
        return LoadCursor(nullptr, IDC_SIZENS);
    case UIMouseCursor::ResizeNWSE:
        return LoadCursor(nullptr, IDC_SIZENWSE);
    case UIMouseCursor::ResizeNESW:
        return LoadCursor(nullptr, IDC_SIZENESW);
    case UIMouseCursor::Move:
        return LoadCursor(nullptr, IDC_SIZEALL);
    default:
        return gameCursor ? gameCursor : LoadCursor(nullptr, IDC_ARROW);
    }
}

void UIPlatformWin32_Install(HWND window, HCURSOR gameCursor)
{
    uiWindow = window;
    fallbackCursor = gameCursor;
    requestedCursor = UIMouseCursor::Arrow;
    UIPlatform_Set(&platform);
}

void UIPlatformWin32_Shutdown()
{
    UIPlatform_Set(nullptr);
    requestedCursor = UIMouseCursor::Arrow;
    uiWindow = nullptr;
    fallbackCursor = nullptr;
}
