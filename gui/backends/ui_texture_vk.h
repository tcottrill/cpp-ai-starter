// SPDX-License-Identifier: MIT
// ui_texture_vk.h
//
// A ready-made UITextureBackend for the Vulkan renderer (UIRendererVK), built
// on vk_core's texture functions.
//
//   UIAtlas_SetTextureBackend(UITextureVK_Backend(ctx));
//
// What it does. Load decodes a PNG with png_loader (any PNG layout becomes
// RGBA8), creates a VK_FORMAT_R8G8B8A8_SRGB texture with the top image row
// first through VK_CreateTextureRGBA8_SRGB_FromPixels, and returns
// (UITextureId)(uintptr_t)(const VkTexture*) as the UITextureId, which is what
// UIRendererVK turns back into a texture. FlippedV() is false. With nearest
// false the texture gets a full mip chain and linear filtering; with nearest
// true it gets one level and point filtering. Wrap is clamp to edge. Load
// returns false and logs one line (file name and reason) when the file cannot
// be decoded or the texture cannot be made.
//
// The backend owns each VkTexture in its own heap allocation, so the address
// inside a UITextureId does not change for as long as the id is in use. Destroy
// frees the texture through VK_DestroyTexture, which is deferred: the image,
// view and sampler are destroyed after the frame slot that may still sample
// them has finished (never a wait for the device), then the VkTexture record
// itself is released.
//
// Lifetime. UITextureVK_Backend(ctx) keeps a reference to ctx, so ctx must
// outlive every texture the backend made. Call UIAtlas_ShutdownAll() while
// the device is alive, before VK_Shutdown. The object returned is owned by
// the module and lives for the whole process; asking again with the same
// context returns the same one. Asking with another context while textures of
// the first are still alive is refused (the first context stays bound and an
// error is logged). Do not destroy a texture (or its atlas) before a draw list
// that uses it has been rendered: the renderer reads the VkTexture at Render
// time. Load and Destroy are for the thread that runs the frame loop, like
// every vk_core texture call.
//
// Files: ui_texture_vk.cpp, with ui_texture_rows.h, png_loader, zip_reader and
// vk_core.
//
// ASCII-only comments.

#pragma once

#include "ui_atlas_cache.h"
#include "vk_core.h"

UITextureBackend* UITextureVK_Backend(VkContext& ctx);
