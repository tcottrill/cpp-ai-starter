#version 450
// SPDX-License-Identifier: MIT
#extension GL_GOOGLE_include_directive : require

// winfont_vk.frag
//
// Thin shell around the shared shade function. If you need to tune the
// perceptual bias, edit winfont_common.glsl -- do NOT duplicate the math
// here. The GL backend compiles the same common file into its inline
// fragment shader, so a single edit updates both paths.

#include "winfont_common.glsl"

layout(location = 0) in vec2 vUV;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 1) uniform sampler2D uTex;

void main()
{
    outColor = winfont_shade(uTex, vUV, vColor);
}
