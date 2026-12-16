// SPDX-License-Identifier: MIT
#pragma once
#include <string>

enum class UIMouseCursor { Arrow, TextBeam, ResizeH, ResizeV, Move, ResizeNWSE, ResizeNESW };
class UIPlatform
{
public:
    virtual ~UIPlatform() = default;
    virtual bool GetClipboardText(std::string& utf8) = 0;
    virtual bool SetClipboardText(const std::string& utf8) = 0;
    virtual void SetMouseCursor(UIMouseCursor cursor) = 0;
    virtual float DoubleClickSeconds() = 0;
};
// The caller owns the adapter. nullptr restores the portable default.
void UIPlatform_Set(UIPlatform* platform);
UIPlatform* UIPlatform_Get();
