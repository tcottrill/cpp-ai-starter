// SPDX-License-Identifier: MIT
#pragma once

// -----------------------------------------------------------------------------
// winfont_common_glsl.h
//
// Embedded source for the winfont shared fragment body. The GL and VK
// backends both need the same math; keeping it here in a single C string
// means we never have to ship the glsl file alongside the binary.
//
// The string exposes exactly one function:
//
//     vec4 winfont_shade(sampler2D tex, vec2 uv, vec4 color);
//
// Whatever shader pastes this in must declare the vertex inputs (vUV,
// vColor) and the uTex sampler itself, then call winfont_shade() from
// main(). See winfont_backend_gl.cpp for a working example.
//
// Tuning the perceptual alpha bias (pow exponent) is done here once and
// picked up by both backends at their next compile.
// -----------------------------------------------------------------------------

namespace winfont
{

// Shared body. Do NOT include a #version directive here -- the outer shader
// (GL inline or VK .frag) is responsible for that before pasting this in.
inline const char* kShadeBodyGLSL = R"glsl(
// Coverage-to-color, straight multiply. Winfont renders glyphs at their
// atlas pixel size (stb_truetype bakes at the requested point size), so
// there's no minification-induced AA compression to compensate for. A
// perceptual pow(coverage, 1/2.2) bias -- needed by BMFont because its
// atlas gets minified on screen -- only introduces distortion here: the
// boosted mid-coverage values make glyph tops look flat and the 1px AA
// ramps get visually clipped.
//
// If you ever want to tune weight for winfont, doing it at atlas-bake
// time (e.g., a 1-2px outline baked into the bitmap) is the right shape,
// not a runtime alpha curve.
vec4 winfont_shade(sampler2D tex, vec2 uv, vec4 color)
{
    float coverage = texture(tex, uv).r;
    return vec4(color.rgb, color.a * coverage);
}
)glsl";

} // namespace winfont
