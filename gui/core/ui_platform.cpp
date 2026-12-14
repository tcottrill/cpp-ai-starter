// SPDX-License-Identifier: MIT
#include "ui_platform.h"
namespace
{
    class DefaultPlatform final : public UIPlatform
    {
        std::string clipboard;
    public:
        bool GetClipboardText(std::string& utf8) override
        {
            utf8 = clipboard;
            return true;
        }
        bool SetClipboardText(const std::string& utf8) override
        {
            clipboard = utf8;
            return true;
        }
        void SetMouseCursor(UIMouseCursor) override
        {
        }
        float DoubleClickSeconds() override
        {
            return 0.5f;
        }
    };
    UIPlatform* installedPlatform = nullptr;
}
void UIPlatform_Set(UIPlatform* platform)
{
    installedPlatform = platform;
}
UIPlatform* UIPlatform_Get()
{
    static DefaultPlatform defaultPlatform;
    return installedPlatform ? installedPlatform : &defaultPlatform;
}
