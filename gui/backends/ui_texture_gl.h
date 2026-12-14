// SPDX-License-Identifier: MIT
// ui_texture_gl.h
//
// A ready-made UITextureBackend for the OpenGL renderer (UIRendererGL).
//
//   UIAtlas_SetTextureBackend(UITextureGL_Backend());
//
// What it does. Load decodes a PNG with png_loader (any PNG layout becomes
// RGBA8), uploads it as a GL_SRGB8_ALPHA8 texture with the bottom image row
// first (image row 0 at v = 1), and returns the texture name as the
// UITextureId. FlippedV() is true. The texture always has one level and no
// mips: with nearest false it is sampled with GL_LINEAR (min and mag), with
// nearest true with GL_NEAREST. Wrap is clamp to edge. This differs from the
// Vulkan loader on purpose (that one makes a mip chain unless nearest): smooth
// atlases are not mipmapped on OpenGL, as UI atlases have always been sampled there.
// Destroy deletes the texture. Load returns false and logs one line (file
// name and reason) when the file cannot be decoded or the upload fails.
//
// Lifetime. Load and Destroy need the host's GL context current on the
// calling thread, and Load needs OpenGL 4.5 (direct state access). Call
// UIAtlas_ShutdownAll() while that context is still current, before the
// context is destroyed; after that the backend holds no GL name. The object
// returned is owned by the module and lives for the whole process; asking for
// it again returns the same one.
//
// Files: ui_texture_gl.cpp, with ui_texture_rows.h, png_loader and zip_reader.
// ui_texture_gl.cpp gets OpenGL through the host's gui_gl_loader.h.
//
// ASCII-only comments.

#pragma once

#include "ui_atlas_cache.h"

UITextureBackend* UITextureGL_Backend();
