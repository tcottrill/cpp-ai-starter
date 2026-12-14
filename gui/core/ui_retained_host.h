// SPDX-License-Identifier: MIT
#pragma once
#ifndef UI_RETAINED_HOST_H
#define UI_RETAINED_HOST_H

#include "ui_draw.h"   // UIDrawList, Vec2

struct UIInputState;
struct UIFontSet;

// -----------------------------------------------------------------------------
// UIRetainedHost
//
// What the retained-mode widgets (ConfirmDialog) need from the program that
// hosts them: the draw list to emit into, the input state to read, the font
// set to measure with, and the canvas size in UI pixels. The host sets it once
// at init with UIRetainedHost_Set(); the pointers are non-owning and must
// outlive every widget use. Before any Set, the pointers are null (widgets do
// nothing that frame) and the canvas is 1920x1080.
//
// ASCII-only comments.
// -----------------------------------------------------------------------------
struct UIRetainedHost
{
    UIDrawList*   draw   = nullptr;
    UIInputState* input  = nullptr;
    UIFontSet*    fonts  = nullptr;
    Vec2          canvas = Vec2(1920.f, 1080.f);
};

void UIRetainedHost_Set(const UIRetainedHost& host);
const UIRetainedHost& UIRetainedHost_Get();

#endif // UI_RETAINED_HOST_H
