// SPDX-License-Identifier: MIT
// The smallest useful vertex shader: the headless tests only need a valid
// SPIR-V module to hand to vkCreateShaderModule. Compiled once to
// test_trivial_vert.spv.inc, which is committed so no glslc is needed.
#version 450

void main()
{
    gl_Position = vec4(0.0, 0.0, 0.0, 1.0);
}
