// SPDX-License-Identifier: MIT
// Smoke test: the flat colour of the triangle (push constants shared with
// smoke_tri.vert).
#version 450

layout(push_constant) uniform Push {
    vec4 pos[3];
    vec4 color;
} pc;

layout(location = 0) out vec4 outColor;

void main()
{
    outColor = pc.color;
}
