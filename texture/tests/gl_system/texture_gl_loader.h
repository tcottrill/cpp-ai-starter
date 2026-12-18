// SPDX-License-Identifier: MIT
// texture_gl_loader.h - the Linux test script's stand-in: the system's OpenGL
// core header with prototypes, enough to compile texture_gl.cpp without
// linking it. A program provides its own header of this name.
#pragma once

#define GL_GLEXT_PROTOTYPES 1
#include <GL/glcorearb.h>
