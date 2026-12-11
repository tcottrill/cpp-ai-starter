// SPDX-License-Identifier: MIT
// vk_format_pipelines.h - a small table of pipelines for one shader set.
//
// With dynamic rendering a pipeline is tied to the formats and sample count of
// the attachments it draws into. A subsystem that can meet several targets
// (an 8-bit sRGB image and a float scene image, with or without depth, with
// or without MSAA) keeps one pipeline per target here. The owner creates the
// pipelines and destroys them (ForEach, then Clear); the table only stores
// handles, never allocates and never calls Vulkan.
#pragma once

#include <cstdint>

#include "vk_vulkan.h"

struct VkPipelineKey
{
    VkFormat color;
    VkFormat depth;      // VK_FORMAT_UNDEFINED when there is no depth attachment
    uint32_t samples;    // 1 for no multisampling

    bool operator==(const VkPipelineKey& o) const
    {
        return color == o.color && depth == o.depth && samples == o.samples;
    }
};

struct VkFormatPipelines
{
    static const uint32_t kMax = 8;

    // VK_NULL_HANDLE if absent.
    VkPipeline Find(const VkPipelineKey& k) const
    {
        for (uint32_t i = 0; i < count_; ++i)
            if (key_[i] == k) return pipeline_[i];
        return VK_NULL_HANDLE;
    }

    // False when the table is full, the key is already present, or the
    // pipeline is null.
    bool Add(const VkPipelineKey& k, VkPipeline p)
    {
        if (count_ >= kMax || p == VK_NULL_HANDLE) return false;
        if (Find(k) != VK_NULL_HANDLE) return false;
        key_[count_] = k;
        pipeline_[count_] = p;
        ++count_;
        return true;
    }

    // Calls f(VkPipeline) for every stored pipeline, so the owner can destroy them.
    template <class F>
    void ForEach(F&& f) const
    {
        for (uint32_t i = 0; i < count_; ++i) f(pipeline_[i]);
    }

    void Clear() { count_ = 0; }

private:
    VkPipelineKey key_[kMax]{};
    VkPipeline pipeline_[kMax]{};
    uint32_t count_ = 0;
};
