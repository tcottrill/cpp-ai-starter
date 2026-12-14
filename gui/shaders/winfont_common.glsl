// SPDX-License-Identifier: MIT
// -----------------------------------------------------------------------------
// winfont_common.glsl
//
// Shared fragment-shader math for the winfont renderer. Compiled into the
// VK frag shader offline via glslang; the GL backend gets this same body
// via winfont_common_glsl.h embedded at build time.
//
// winfont_shade() is called from main() in each backend's frag shader.
// -----------------------------------------------------------------------------

vec4 winfont_shade(sampler2D tex, vec2 uv, vec4 color)
{
    // Coverage-to-color, straight multiply. Winfont renders glyphs at their
    // atlas pixel size, so there's no minification-induced AA compression
    // to compensate for. A perceptual pow(coverage, 1/2.2) bias -- needed
    // by a bitmap-font renderer because its atlas gets minified on screen -- only introduces
    // distortion here: the boosted mid-coverage values make glyph tops look
    // flat and the 1px AA ramps get visually clipped.
    float coverage = texture(tex, uv).r;
    return vec4(color.rgb, color.a * coverage);
}
