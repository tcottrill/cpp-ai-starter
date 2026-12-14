#version 450
// SPDX-License-Identifier: MIT

layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUV;

layout(set = 0, binding = 0) uniform Projection {
    mat4 mvp;
} u;

layout(location = 0) out vec2 vUV;

void main() {
    vUV = aUV;
    gl_Position = u.mvp * vec4(aPos, 0.0, 1.0);
}
