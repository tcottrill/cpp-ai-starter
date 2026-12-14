#version 450
// SPDX-License-Identifier: MIT

// winfont_vk.vert
//
// Renderer-agnostic glyph vertex. The matching C++ vertex type is
// winfont::FontVertex { float x, y, u, v, r, g, b, a } so the format is
// exactly two vec2 followed by a vec4 of normalized float color.
//
// The projection matrix uProj converts from winfont's pixel coordinates
// (y-down by default; the engine builds the ortho to match) straight to
// clip space. No viewport flip games needed here -- the backend's dynamic
// viewport handles Y orientation.

layout(location = 0) in vec2 inPos;
layout(location = 1) in vec2 inUV;
layout(location = 2) in vec4 inColor;

layout(location = 0) out vec2 vUV;
layout(location = 1) out vec4 vColor;

layout(set = 0, binding = 0) uniform UBO {
    mat4 uProj;
} ubo;

void main()
{
    vUV = inUV;
    vColor = inColor;
    gl_Position = ubo.uProj * vec4(inPos, 0.0, 1.0);
}
