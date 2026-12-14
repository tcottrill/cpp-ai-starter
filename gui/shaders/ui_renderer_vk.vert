#version 450
// SPDX-License-Identifier: MIT

// ui_renderer_vk.vert
// Colored 2D triangles. Input is ui_renderer_vk::PrimitiveVertex:
// { float x, y, r, g, b, a } -- vec2 position + vec4 color.

layout(location = 0) in vec2 inPos;
layout(location = 1) in vec4 inColor;

layout(location = 0) out vec4 vColor;

layout(set = 0, binding = 0) uniform UBO {
    mat4 uMVP;
} ubo;

void main()
{
    vColor = inColor;
    gl_Position = ubo.uMVP * vec4(inPos, 0.0, 1.0);
}
