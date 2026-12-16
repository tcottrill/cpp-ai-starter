// SPDX-License-Identifier: MIT
#include "ui_platform_linux.h"
#include "ui_platform.h"

// The portable default of ui_platform.cpp is the Linux behaviour for now
// (in-memory clipboard, 0.5 second double-click) except for the cursor, so
// everything else is passed on to it. The clipboard text lives in that default
// and is kept across installs.
namespace
{
    class LinuxPlatform final : public UIPlatform
    {
    public:
        UIPlatform* base = nullptr;
        void (*setCursor)(UIMouseCursor) = nullptr;
        bool GetClipboardText(std::string& utf8) override { return base->GetClipboardText(utf8); }
        bool SetClipboardText(const std::string& utf8) override { return base->SetClipboardText(utf8); }
        void SetMouseCursor(UIMouseCursor cursor) override { setCursor(cursor); }
        float DoubleClickSeconds() override { return base->DoubleClickSeconds(); }
    } platform;
}

void UIPlatformLinux_Install(void (*setCursor)(UIMouseCursor))
{
    UIPlatform_Set(nullptr);   // drops any platform installed before; Get() is now the default
    if (!setCursor)
        return;
    platform.base = UIPlatform_Get();
    platform.setCursor = setCursor;
    UIPlatform_Set(&platform);
}
