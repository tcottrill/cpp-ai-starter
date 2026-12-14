#version 450
// SPDX-License-Identifier: MIT

layout(location = 0) in vec2 vUV;

layout(set = 0, binding = 1) uniform sampler2D uTex;

layout(push_constant) uniform PC {
    vec4  tint;
    float brightness;
} pc;

layout(location = 0) out vec4 outColor;

void main() {
    vec4 tex = texture(uTex, vUV);
    outColor = vec4(tex.rgb * pc.brightness * pc.tint.rgb,
                    tex.a   * pc.tint.a);
}
