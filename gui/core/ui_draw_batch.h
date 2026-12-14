// SPDX-License-Identifier: MIT
#pragma once
#include "ui_draw.h"
#include "ui_draw_order.h"

// Uniform tint/brightness stay unchanged: merge only adjacent compatible draws.
inline bool UIDrawSpriteCompatible(const UIDrawSpriteRectCommand& a, const UIDrawSpriteRectCommand& b)
{
    return a.texture && a.texture == b.texture && a.tint.x == b.tint.x &&
        a.tint.y == b.tint.y && a.tint.z == b.tint.z && a.tint.w == b.tint.w &&
        a.brightness == b.brightness;
}
inline size_t UIDrawSpriteBatchCount(const UIDrawList& list, const UIDrawOrder& order, size_t start)
{
    const auto& first = order.At(list, start).spriteRect;
    size_t count = 1;
    while (start + count < order.Size())
    {
        const auto& next = order.At(list, start + count);
        if (next.type != UIDrawCommandType::SpriteRect || !UIDrawSpriteCompatible(first, next.spriteRect)) break;
        ++count;
    }
    return count;
}
inline bool UIDrawTextBatchContinues(const void* active, const void* next, UIDrawCommandType type)
{
    return active && active == next && type == UIDrawCommandType::Text;
}
