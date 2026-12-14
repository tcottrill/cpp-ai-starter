#version 450
// SPDX-License-Identifier: MIT

// ui_renderer_vk.frag
// Pure color passthrough. Text is rendered separately by winfont's VK
// backend, which nests its draws inside the pass we opened.

layout(location = 0) in vec4 vColor;
layout(location = 0) out vec4 outColor;

void main()
{
    outColor = vColor;
}
