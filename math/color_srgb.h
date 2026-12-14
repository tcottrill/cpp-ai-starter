// SPDX-License-Identifier: MIT
#pragma once

#ifndef COLOR_SRGB_H
#define COLOR_SRGB_H

#include <cmath>
#include <cstdint>

#include "MathUtils.h"

// -----------------------------------------------------------------------------
// color_srgb.h
//
// Engine-wide helpers for authoring colors in sRGB space and getting the
// LINEAR vec4 the renderer wants. The whole pipeline (UI, sprites, fast_poly,
// debug draw, etc.) renders in linear space with sRGB-encoded output, so a
// raw vec4(0.5, 0.5, 0.5) is medium-bright on screen, not the medium grey a
// color picker would suggest. These helpers do the standard sRGB -> linear
// conversion so theme / tint / clear-color authoring can use intuitive
// numbers:
//
//     // pick the panel fill the same way you'd type the hex into a picker
//     panel.colors.normalFill = SRGB(0.05f, 0.31f, 0.42f, 1.0f);
//     panel.colors.normalFill = SRGBHex(0x33B9F2);
//
//     // tint a sprite to the brand-blue
//     sprite.tint = SRGBHex(0x1C9FD7);
//
//     // clear-color (set in your scene init)
//     g_rc.clearColor = SRGB(0.10f, 0.10f, 0.14f, 1.0f);
//
// All helpers are header-inline; including this header has no link cost.
// ASCII-only comments.
// -----------------------------------------------------------------------------

// Standard piecewise sRGB-to-linear curve. Input expected in [0, 1].
inline float Srgb_ChannelToLinear(float c)
{
    if (c <= 0.04045f)
        return c / 12.92f;
    return std::pow((c + 0.055f) / 1.055f, 2.4f);
}

// Convert four sRGB channels (0..1) into a linear vec4. Alpha is treated
// as-is -- the convention everywhere in the engine is "linear alpha".
inline aae::math::vec4 SRGB(float r, float g, float b, float a)// = 1.0f)
{
    return aae::math::vec4(
        Srgb_ChannelToLinear(r),
        Srgb_ChannelToLinear(g),
        Srgb_ChannelToLinear(b),
        a);
}

// 24-bit RGB hex literal: 0xRRGGBB. Alpha defaults to 1.0; pass an alpha
// 0..1 for transparency without needing to encode it into the hex code.
inline aae::math::vec4 SRGBHex(uint32_t rgb, float a = 1.0f)
{
    const float r = ((rgb >> 16) & 0xFFu) / 255.0f;
    const float g = ((rgb >>  8) & 0xFFu) / 255.0f;
    const float b = ( rgb        & 0xFFu) / 255.0f;
    return SRGB(r, g, b, a);
}

// Packed 8-bit colour (MAKE_RGBA order: red in the low byte, alpha in the
// high byte) authored in sRGB, to the same packing holding linear values,
// for renderers that take a packed tint and use it as linear (sprites, the
// textured-rect renderer). Alpha is kept. White and black are unchanged;
// 8 bits of linear store dark tints coarsely (sRGB 1..12 all become 0 or 1).
inline uint32_t SRGBPackedToLinear(uint32_t rgba)
{
    auto ch = [](uint32_t v) -> uint32_t {
        const float lin = Srgb_ChannelToLinear((float)(v & 0xFFu) / 255.0f);
        return (uint32_t)(lin * 255.0f + 0.5f);
    };
    return ch(rgba) | (ch(rgba >> 8) << 8) | (ch(rgba >> 16) << 16) | (rgba & 0xFF000000u);
}

#endif // COLOR_SRGB_H
