// SPDX-License-Identifier: MIT
// Smoke test: one triangle whose three clip-space corners (z is the depth)
// and colour come from push constants, so the test needs no vertex buffer.
#version 450

layout(push_constant) uniform Push {
    vec4 pos[3];
    vec4 color;
} pc;

void main()
{
    gl_Position = vec4(pc.pos[gl_VertexIndex].xyz, 1.0);
}
