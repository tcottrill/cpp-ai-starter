// SPDX-License-Identifier: MIT
#include "ui_texture_vk.h"
#include "ui_texture_rows.h"

#include "sys_log.h"

#include <cstdint>
#include <memory>
#include <unordered_map>

namespace
{
    class VKTextureBackend final : public UITextureBackend
    {
    public:
        // Returns false when textures made against another context are still alive.
        bool Bind(VkContext& ctx)
        {
            if (ctx_ == &ctx)
                return true;
            if (!textures_.empty())
                return false;
            ctx_ = &ctx;
            return true;
        }

        bool Load(const std::string& pngPath, bool nearest,
                  UITextureId& outId, int& outW, int& outH) override
        {
            if (!ctx_)
            {
                LOG_ERROR("UITextureVK: '%s': no Vulkan context", pngPath.c_str());
                return false;
            }
            UITextureImage image;
            std::string reason;
            if (!UITextureRows_Decode(pngPath, image, reason))
            {
                LOG_ERROR("UITextureVK: '%s': %s", pngPath.c_str(), reason.c_str());
                return false;
            }

            // Top row first, as decoded: no copy, no flip (FlippedV() is false).
            std::vector<unsigned char> scratch;
            const unsigned char* upload =
                UITextureRows_Order(image.rgba.data(), image.width, image.height, false, scratch);

            std::unique_ptr<VkTexture> texture(new VkTexture());
            if (!VK_CreateTextureRGBA8_SRGB_FromPixels(*ctx_, upload, (uint32_t)image.width,
                                                       (uint32_t)image.height, *texture,
                                                       /*generateMips=*/!nearest,
                                                       /*nearestFilter=*/nearest))
            {
                LOG_ERROR("UITextureVK: '%s': texture creation failed (%dx%d)",
                          pngPath.c_str(), image.width, image.height);
                return false;   // vk_core leaves an empty texture on failure; the record is freed here
            }

            const UITextureId id = (UITextureId)(uintptr_t)texture.get();
            textures_[id] = std::move(texture);
            outId = id;
            outW  = image.width;
            outH  = image.height;
            return true;
        }

        void Destroy(UITextureId id) override
        {
            auto it = textures_.find(id);
            if (it == textures_.end())
                return;
            // Deferred inside vk_core: image, view and sampler outlive the frames in flight.
            // Only the VkTexture record is freed here; the renderer does not read it after this.
            if (ctx_)
                VK_DestroyTexture(*ctx_, *it->second);
            textures_.erase(it);
        }

        bool FlippedV() const override { return false; }

    private:
        VkContext* ctx_ = nullptr;
        std::unordered_map<UITextureId, std::unique_ptr<VkTexture>> textures_;
    };

    VKTextureBackend& Instance()
    {
        static VKTextureBackend backend;
        return backend;
    }
}

UITextureBackend* UITextureVK_Backend(VkContext& ctx)
{
    VKTextureBackend& backend = Instance();
    if (!backend.Bind(ctx))
        LOG_ERROR("UITextureVK_Backend: textures of another Vulkan context are still alive; "
                  "call UIAtlas_ShutdownAll first. The earlier context stays bound.");
    return &backend;
}
