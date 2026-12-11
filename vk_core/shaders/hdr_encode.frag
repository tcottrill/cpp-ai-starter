// SPDX-License-Identifier: MIT
// hdr_encode.frag - the HDR10 encode pass (vk_hdr.cpp).
//
// Reads the float scene image and writes PQ-encoded BT.2020 to the 10-bit
// swapchain. Scene values are LINEAR light with BT.709 primaries, 1.0 = paper
// white (SDR white); values above 1.0 are allowed.
//
//   lin  = max(scene, 0)
//   SDR tone (sdrTone 1 = gamma22): the SDR range is reshaped to what an SDR
//     monitor shows, which decodes sRGB-encoded values with a 2.2 power
//     curve: pow(srgbEncode(lin), 2.2). sdrTone 0 = srgb leaves lin as is.
//     Values at or above 1.0 are untouched in both modes.
//   nits = lin * paperWhite
//   overshoot limit: the brightest channel is unchanged up to peakNits and
//     rolls off toward ceilNits above it; all three channels are scaled
//     together, so the hue is kept.
//   BT.709 -> BT.2020 primaries, then ST.2084 (PQ) inverse EOTF.
//
// passThrough (test mode, hdr::kModeTest): the swapchain is the ordinary SDR
// one, so the scene value is written out unchanged (an _SRGB swapchain
// encodes it itself). This runs the float scene image and this pass on a
// machine with no HDR display and gives the SDR picture.
//
// hdr_math.h is the C++ mirror of this file (hdr::EncodePixel) and is what
// the unit tests check; keep the two in step. The push values come from
// VkHdrEncodeValues (vk_hdr.h), which calls hdr_math.h.
//
// Regenerate hdr_encode_frag.spv.inc with tools/compile_shaders.py.
#version 450

layout(set = 0, binding = 0) uniform sampler2D uScene;

layout(push_constant) uniform Push {
    float paperWhite;   // nits that scene value 1.0 maps to
    float peakNits;     // values up to here pass unchanged
    float ceilNits;     // absolute ceiling (>= peakNits); also the metadata MaxCLL
    float sdrTone;      // 0 = srgb (exact), 1 = gamma22 (SDR monitor look)
    float passThrough;  // 1 = write the scene value unchanged (SDR swapchain)
} pc;

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 outColor;

vec3 SrgbEncode(vec3 lin)
{
    vec3 lo = lin * 12.92;
    vec3 hi = 1.055 * pow(lin, vec3(1.0 / 2.4)) - 0.055;
    return mix(hi, lo, lessThanEqual(lin, vec3(0.0031308)));
}

vec3 PqEncode(vec3 nits)
{
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;

    vec3 y  = clamp(nits, vec3(0.0), vec3(10000.0)) / 10000.0;
    vec3 ym = pow(y, vec3(m1));
    return pow((c1 + c2 * ym) / (1.0 + c3 * ym), vec3(m2));
}

void main()
{
    vec3 lin = max(texture(uScene, vUV).rgb, vec3(0.0));

    if (pc.passThrough > 0.5)
    {
        outColor = vec4(lin, 1.0);
        return;
    }

    if (pc.sdrTone > 0.5)
    {
        vec3 sdr = pow(SrgbEncode(min(lin, vec3(1.0))), vec3(2.2));
        lin = mix(sdr, lin, greaterThanEqual(lin, vec3(1.0)));
    }

    vec3 nits = lin * pc.paperWhite;

    float m = max(nits.r, max(nits.g, nits.b));
    if (m > pc.peakNits)
    {
        float room = pc.ceilNits - pc.peakNits;
        float lim  = (room > 0.0)
            ? pc.peakNits + room * (1.0 - exp(-(m - pc.peakNits) / room))
            : pc.peakNits;
        nits *= lim / m;
    }

    // BT.709 -> BT.2020 (rows are output R, G, B). GLSL mat3 is column-major,
    // so the matrix is written transposed and applied as M * v.
    const mat3 kBt709ToBt2020 = mat3(
        0.6274, 0.0691, 0.0164,
        0.3293, 0.9195, 0.0880,
        0.0433, 0.0114, 0.8956);
    vec3 rec2020 = kBt709ToBt2020 * nits;

    outColor = vec4(PqEncode(rec2020), 1.0);
}
