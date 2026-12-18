// SPDX-License-Identifier: MIT
// texture_vk.cpp: see texture_vk.h.

#include "texture_vk.h"

#include "sys_log.h"

#include <utility>

namespace tex {

namespace {
const char* const kWho = "TextureVK";
}

TextureVK::~TextureVK()
{
    Destroy();
}

TextureVK::TextureVK(TextureVK&& other) noexcept
{
    MoveFrom(other);
}

TextureVK& TextureVK::operator=(TextureVK&& other) noexcept
{
    if (this != &other) {
        Destroy();
        MoveFrom(other);
    }
    return *this;
}

void TextureVK::MoveFrom(TextureVK& other) noexcept
{
    ctx_ = other.ctx_;
    texture_ = other.texture_;
    serial_ = other.serial_;
    options_ = other.options_;
    name_ = std::move(other.name_);
    other.ctx_ = nullptr;
    other.texture_ = VkTexture();
    other.serial_ = 0;
    other.name_.clear();
}

bool TextureVK::Load(VkContext& ctx, const std::filesystem::path& file, const Options& options)
{
    Destroy();
    Image image;
    if (!detail::ReadForUpload(file, options, image, kWho))
        return false;
    return Upload(ctx, image, options, detail::PathText(file));
}

bool TextureVK::LoadFromZip(VkContext& ctx, const std::filesystem::path& zipFile, std::string_view entry,
                            const Options& options)
{
    Destroy();
    Image image;
    std::string name;
    if (!detail::ReadForUploadFromZip(zipFile, entry, options, image, name, kWho))
        return false;
    return Upload(ctx, image, options, name);
}

bool TextureVK::LoadFromMemory(VkContext& ctx, const uint8_t* fileData, size_t size, const Options& options,
                               std::string_view name)
{
    Destroy();
    Image image;
    if (!detail::DecodeForUpload(fileData, size, options, name, image, kWho))
        return false;
    return Upload(ctx, image, options, name);
}

bool TextureVK::Create(VkContext& ctx, const uint8_t* rgba, size_t byteCount, int width, int height,
                       const Options& options, std::string_view name)
{
    Destroy();
    if (!detail::PixelsValid(rgba, width, height, byteCount)) {
        LOG_ERROR("%s: '%.*s': bad pixels (%dx%d, %zu bytes; need width * height * 4)", kWho, (int)name.size(),
                  name.data(), width, height, byteCount);
        return false;
    }
    Image image;
    image.width = width;
    image.height = height;
    image.sourceChannels = 4;
    image.rgba.assign(rgba, rgba + byteCount);
    detail::PrepareForUpload(image.rgba.data(), image.width, image.height, options);
    return Upload(ctx, image, options, name);
}

bool TextureVK::Upload(VkContext& ctx, const Image& image, const Options& options, std::string_view name)
{
    const std::string label(name);

    VkTextureDesc desc;
    desc.format = options.colorSpace == ColorSpace::SRGB ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    desc.width = (uint32_t)image.width;
    desc.height = (uint32_t)image.height;
    desc.generateMips = options.mips;
    desc.filter = options.filter == Filter::Nearest ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
    desc.addressMode = options.wrap == Wrap::Repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT
                                                    : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    // Every texture can be copied from (a screenshot, a debug view, a test's
    // readback), with or without mips; vk_core adds this itself only with mips.
    desc.extraUsage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT;

    VkTexture made;
    if (!VK_CreateTexture(ctx, desc, image.rgba.data(), image.rgba.size(), made)) {
        // vk_core has logged the cause through its own callback.
        LOG_ERROR("%s: '%s': texture creation failed (%dx%d)", kWho, label.c_str(), image.width, image.height);
        return false;
    }

    ctx_ = &ctx;
    texture_ = made;
    options_ = options;
    name_ = label;
    serial_ = detail::InventoryAdd(name_, image.width, image.height, texture_.mipLevels, Api::Vulkan);
    return true;
}

bool TextureVK::Update(const uint8_t* rgba, size_t byteCount)
{
    if (!valid() || !ctx_) {
        LOG_ERROR("%s: Update on an empty texture", kWho);
        return false;
    }
    if (!detail::PixelsValid(rgba, width(), height(), byteCount)) {
        LOG_ERROR("%s: '%s': Update needs %dx%d RGBA8 (%zu bytes given)", kWho, name_.c_str(), width(), height(),
                  byteCount);
        return false;
    }
    bool ok;
    if (options_.flipRows || options_.premultiply) {
        std::vector<uint8_t> flipped(rgba, rgba + byteCount);
        detail::PrepareForUpload(flipped.data(), width(), height(), options_);
        ok = VK_UpdateTexture(*ctx_, texture_, flipped.data(), byteCount);
    } else {
        ok = VK_UpdateTexture(*ctx_, texture_, rgba, byteCount);
    }
    if (!ok)
        LOG_ERROR("%s: '%s': Update failed", kWho, name_.c_str());
    return ok;
}

void TextureVK::Destroy()
{
    if (valid() && ctx_) {
        VK_DestroyTexture(*ctx_, texture_);   // deferred; resets the struct
        detail::InventoryRemove(serial_);
    }
    ctx_ = nullptr;
    texture_ = VkTexture();
    serial_ = 0;
    options_ = Options();
    name_.clear();
}

} // namespace tex
