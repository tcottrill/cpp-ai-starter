// SPDX-License-Identifier: MIT
// ui_texture_rows.h
//
// The GPU-free half of the texture loaders (ui_texture_gl.cpp and
// ui_texture_vk.cpp): decode a PNG file to RGBA8, and put the rows in the
// order a backend uploads them. Both are here, in one header, so the module's
// tests can call them without a GL context or a Vulkan device.
//
// Decode: png_loader converts every PNG layout it reads (grey, grey+alpha,
// palette, RGB, 16-bit, tRNS) to 8-bit RGBA, straight alpha, top row first.
//
// Row order: OpenGL uploads the bottom row first, so image row 0 lands at
// v = 1 and the backend reports FlippedV() == true. Vulkan uploads the top row
// first and reports false. The atlas cache stores its V values to match
// (LESSONS.md, item 3).
//
// This is one of the files allowed to include png_loader.h.
//
// ASCII-only comments.

#pragma once

#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

#include "png_loader.h"

struct UITextureImage
{
    int width  = 0;
    int height = 0;
    std::vector<unsigned char> rgba;   // width * height * 4 bytes, top row first
};

// Decodes pngPath to RGBA8. On failure returns false, sets reason to a short
// text and leaves out empty. The path is opened as png_loader opens a narrow
// path.
inline bool UITextureRows_Decode(const std::string& pngPath, UITextureImage& out, std::string& reason)
{
    out = UITextureImage();
    reason.clear();
    int w = 0, h = 0, sourceChannels = 0;
    unsigned char* pixels = png_loader::load(pngPath.c_str(), &w, &h, &sourceChannels, png_loader::rgba);
    if (!pixels)
    {
        const char* why = png_loader::failure_reason();
        reason = (why && *why) ? why : "could not read or decode the file";
        return false;
    }
    if (w <= 0 || h <= 0)
    {
        png_loader::image_free(pixels);
        reason = "image has no pixels";
        return false;
    }
    const size_t bytes = (size_t)w * (size_t)h * 4u;
    try
    {
        out.rgba.assign(pixels, pixels + bytes);
    }
    catch (...)
    {
        png_loader::image_free(pixels);
        out = UITextureImage();
        reason = "out of memory";
        return false;
    }
    png_loader::image_free(pixels);
    out.width  = w;
    out.height = h;
    return true;
}

// Returns the pixels in upload order. bottomRowFirst false (Vulkan): the
// input pointer itself, no copy. True (OpenGL): scratch is filled with the
// rows reversed and its data is returned; the input is not modified. The
// pointer stays valid while rgba and scratch do. rgba is w * h * 4 bytes,
// top row first.
inline const unsigned char* UITextureRows_Order(const unsigned char* rgba, int w, int h,
                                                bool bottomRowFirst, std::vector<unsigned char>& scratch)
{
    if (!bottomRowFirst || h <= 1)
        return rgba;
    const size_t row = (size_t)w * 4u;
    scratch.resize(row * (size_t)h);
    for (int y = 0; y < h; ++y)
        std::memcpy(scratch.data() + row * (size_t)y, rgba + row * (size_t)(h - 1 - y), row);
    return scratch.data();
}
