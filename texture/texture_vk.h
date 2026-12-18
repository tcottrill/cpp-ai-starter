// SPDX-License-Identifier: MIT
// texture_vk.h: tex::TextureVK, one Vulkan 2D texture (image, view and
// sampler) made from a picture file or from RGBA8 pixels, through vk_core.
// See texture.h for the options and the row order.
//
//   tex::TextureVK ship;
//   if (!ship.Load(ctx, "art/ship.png")) ...             // sRGB, linear, mips, clamp
//   tex::TextureVK tiles;
//   tiles.LoadFromZip(ctx, "art.zip", "tiles.png", tex::PixelArt());
//   VkDescriptorImageInfo info{ ship.sampler(), ship.view(),
//                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
//   ...
//   ship.Destroy();                                      // or let it go out of scope
//
// What it makes. VK_FORMAT_R8G8B8A8_SRGB for ColorSpace::SRGB,
// VK_FORMAT_R8G8B8A8_UNORM for ColorSpace::Linear, through VK_CreateTexture:
// a full mip chain with Options::mips where the device can blit the format
// (one level otherwise, which is not an error), linear or nearest filter (the
// mipmap mode follows the filter), clamp to edge or repeat. The image is left
// in SHADER_READ_ONLY_OPTIMAL and has TRANSFER_SRC usage, so it can be copied
// from (a screenshot, a debug view).
//
// Lifetime. Each texture keeps a pointer to the VkContext it was made with,
// so the context must outlive it: destroy every TextureVK, or let it go out
// of scope, before VK_Shutdown. Destroy is deferred inside vk_core (the image,
// view and sampler are freed after the frames that may still sample them), so
// it never waits for the device and is safe in the middle of a frame.
// Move-only; moving changes the address vk() returns.
//
// Calls are for the thread that owns the context, like every vk_core texture
// call. Every failure logs one LOG_ERROR line (name and reason), returns false
// and leaves the object empty; a texture it held before the call is destroyed
// first.
//
// Include this header before any other Vulkan header (it includes vk_core.h).

#pragma once

#include "texture.h"
#include "vk_core.h"

namespace tex {

class TextureVK {
public:
    TextureVK() = default;
    ~TextureVK();
    TextureVK(const TextureVK&) = delete;
    TextureVK& operator=(const TextureVK&) = delete;
    TextureVK(TextureVK&& other) noexcept;
    TextureVK& operator=(TextureVK&& other) noexcept;

    // A PNG, JPEG or WebP file; a zip entry; a file image already in memory.
    bool Load(VkContext& ctx, const std::filesystem::path& file, const Options& options = Options());
    bool LoadFromZip(VkContext& ctx, const std::filesystem::path& zipFile, std::string_view entry,
                     const Options& options = Options());
    bool LoadFromMemory(VkContext& ctx, const uint8_t* fileData, size_t size, const Options& options = Options(),
                        std::string_view name = std::string_view());

    // Tightly packed RGBA8, first row at v = 0 (after flipRows, if set).
    // byteCount must be width * height * 4.
    bool Create(VkContext& ctx, const uint8_t* rgba, size_t byteCount, int width, int height,
                const Options& options = Options(), std::string_view name = std::string_view());

    // Replaces every texel (same size) and rebuilds the mip chain. For
    // pictures that change: an emulator screen, a video frame.
    bool Update(const uint8_t* rgba, size_t byteCount);

    void Destroy();

    bool valid() const { return texture_.image != VK_NULL_HANDLE; }
    const VkTexture& vk() const { return texture_; }
    VkImageView view() const { return texture_.view; }
    VkSampler sampler() const { return texture_.sampler; }
    int width() const { return (int)texture_.width; }
    int height() const { return (int)texture_.height; }
    uint32_t mipLevels() const { return texture_.mipLevels; }
    const Options& options() const { return options_; }
    const std::string& name() const { return name_; }

private:
    bool Upload(VkContext& ctx, const Image& image, const Options& options, std::string_view name);
    void MoveFrom(TextureVK& other) noexcept;

    VkContext*  ctx_ = nullptr;
    VkTexture   texture_;
    uint64_t    serial_ = 0;
    Options     options_;
    std::string name_;
};

} // namespace tex
