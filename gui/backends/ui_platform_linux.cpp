// SPDX-License-Identifier: MIT
#include "ui_platform_linux.h"
#include "ui_platform.h"

// The portable default of ui_platform.cpp is the Linux behaviour for now
// (in-memory clipboard, 0.5 second double-click) wherever the host gives no
// function of its own. The clipboard text lives in that default
// and is kept across installs.
namespace
{
    class LinuxPlatform final : public UIPlatform
    {
    public:
        UIPlatform* base = nullptr;
        void (*setCursor)(UIMouseCursor) = nullptr;
        bool (*getClipboard)(std::string&) = nullptr;
        bool (*setClipboard)(const std::string&) = nullptr;
        bool GetClipboardText(std::string& utf8) override
        {
            return getClipboard ? getClipboard(utf8) : base->GetClipboardText(utf8);
        }
        bool SetClipboardText(const std::string& utf8) override
        {
            return setClipboard ? setClipboard(utf8) : base->SetClipboardText(utf8);
        }
        void SetMouseCursor(UIMouseCursor cursor) override
        {
            if (setCursor) setCursor(cursor);
        }
        float DoubleClickSeconds() override { return base->DoubleClickSeconds(); }
    } platform;
}

void UIPlatformLinux_Install(void (*setCursor)(UIMouseCursor), bool (*getClipboard)(std::string&),
    bool (*setClipboard)(const std::string&))
{
    UIPlatform_Set(nullptr);   // drops any platform installed before; Get() is now the default
    if (!setCursor && !getClipboard && !setClipboard)
        return;
    platform.base = UIPlatform_Get();
    platform.setCursor = setCursor;
    platform.getClipboard = getClipboard;
    platform.setClipboard = setClipboard;
    UIPlatform_Set(&platform);
}
