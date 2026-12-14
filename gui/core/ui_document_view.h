// SPDX-License-Identifier: MIT
#pragma once
#include "ui_draw.h"
namespace UIDocument {
struct CanvasView {
    Vec2 origin{0,0};
    float scale=1;
    Rect2D viewport{0,0,1920,1080};
    Vec2 ToDocument(Vec2) const;
    Vec2 ToView(Vec2) const;
    void Append(const UIDrawList&,UIDrawList&) const;
};
}
