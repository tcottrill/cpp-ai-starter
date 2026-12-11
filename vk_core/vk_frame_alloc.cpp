// SPDX-License-Identifier: MIT
// vk_frame_alloc.cpp - VkFrameArena and VkDescriptorRing. See vk_frame_alloc.h
// for the contract. Nothing here waits for the device: reuse of a slot is safe
// because the owner calls BeginFrame after the slot's fence wait, and anything
// released goes through VK_DeferDestroy.
#include "vk_internal.h"

// ---------------------------------------------------------------- VkFrameArena

bool VkFrameArena::Init(VkContext& ctx, VkBufferUsageFlags usage, VkDeviceSize initialBytes)
{
    if (inited_) {
        VKC_ERROR("VkFrameArena::Init: already initialized");
        return false;
    }
    if (!ctx.device || !ctx.impl) {
        VKC_ERROR("VkFrameArena::Init: context is not initialized");
        return false;
    }
    if (initialBytes == 0) initialBytes = 256;
    // Built in locals and stored only when both slots exist, so a failure
    // leaves no half-built arena.
    VkBufferRes made[VkContext::kFramesInFlight];
    for (uint32_t i = 0; i < VkContext::kFramesInFlight; ++i) {
        if (!VK_CreateBuffer(ctx, initialBytes, usage, VkMemUse::CpuToGpu, made[i])) {
            for (uint32_t j = 0; j < i; ++j)
                VK_DestroyBuffer(ctx, made[j]);
            return false;
        }
    }
    for (uint32_t i = 0; i < VkContext::kFramesInFlight; ++i) {
        buf_[i] = made[i];
        head_[i] = 0;
    }
    usage_ = usage;
    cur_ = 0;
    began_ = false;
    inited_ = true;
    return true;
}

void VkFrameArena::Shutdown(VkContext& ctx)
{
    if (!inited_) return;
    for (uint32_t i = 0; i < VkContext::kFramesInFlight; ++i) {
        VK_DestroyBuffer(ctx, buf_[i]);
        head_[i] = 0;
    }
    inited_ = false;
    began_ = false;
}

void VkFrameArena::BeginFrame(VkContext&, uint32_t frameIndex)
{
    if (!inited_) return;
    if (frameIndex >= VkContext::kFramesInFlight) {
        VKC_ERROR("VkFrameArena::BeginFrame: frame index %u out of range", frameIndex);
        return;
    }
    cur_ = frameIndex;
    head_[cur_] = 0;
    began_ = true;
}

VkArenaAlloc VkFrameArena::Alloc(VkContext& ctx, VkDeviceSize size, VkDeviceSize align)
{
    VkArenaAlloc out;
    if (!inited_ || !began_) return out;
    if (size == 0) size = 1;
    if (align == 0) align = 1;

    VkBufferRes& buf = buf_[cur_];
    VkDeviceSize start = 0;
    if (!VkArenaFits(head_[cur_], buf.size, size, align, start)) {
        // Grow: a fresh buffer starts at offset 0, which every alignment
        // accepts, so `size` alone decides the new capacity.
        const VkDeviceSize cap = VkArenaGrownCapacity(buf.size, size);
        if (cap == 0) {
            VKC_ERROR("VkFrameArena::Alloc: request of %llu bytes is too large", (unsigned long long)size);
            return out;
        }
        VkBufferRes grown;
        if (!VK_CreateBuffer(ctx, cap, usage_, VkMemUse::CpuToGpu, grown))
            return out;
        // Earlier ranges of this frame point into the old buffer; the deferred
        // destroy keeps it alive until this slot's fence has been waited.
        VK_DestroyBuffer(ctx, buf);
        buf = grown;
        head_[cur_] = 0;
        start = 0;
    }
    head_[cur_] = start + size;
    out.buffer = buf.buffer;
    out.offset = start;
    out.ptr = static_cast<uint8_t*>(buf.mapped) + start;
    return out;
}

VkDeviceSize VkFrameArena::Capacity(uint32_t frameIndex) const
{
    return (inited_ && frameIndex < VkContext::kFramesInFlight) ? buf_[frameIndex].size : 0;
}

VkDeviceSize VkFrameArena::Offset(uint32_t frameIndex) const
{
    return (inited_ && frameIndex < VkContext::kFramesInFlight) ? head_[frameIndex] : 0;
}

// ---------------------------------------------------------------- VkDescriptorRing

bool VkDescriptorRing::Init(VkContext& ctx, const VkDescriptorPoolSize* sizes, uint32_t sizeCount,
                            uint32_t setsPerPool)
{
    if (inited_) {
        VKC_ERROR("VkDescriptorRing::Init: already initialized");
        return false;
    }
    if (!ctx.device || !ctx.impl) {
        VKC_ERROR("VkDescriptorRing::Init: context is not initialized");
        return false;
    }
    if (!sizes || sizeCount == 0 || setsPerPool == 0) {
        VKC_ERROR("VkDescriptorRing::Init: needs pool sizes and a set count above zero");
        return false;
    }
    sizes_.assign(sizes, sizes + sizeCount);
    setsPerPool_ = setsPerPool;
    for (Slot& s : slots_) s = Slot{};
    curSlot_ = 0;
    began_ = false;
    inited_ = true;
    return true;
}

void VkDescriptorRing::Shutdown(VkContext& ctx)
{
    if (!inited_) return;
    for (Slot& s : slots_) {
        for (VkDescriptorPool p : s.pools)
            VK_DeferDestroy(ctx, p);
        s = Slot{};
    }
    sizes_.clear();
    setsPerPool_ = 0;
    inited_ = false;
    began_ = false;
}

void VkDescriptorRing::BeginFrame(VkContext& ctx, uint32_t frameIndex)
{
    if (!inited_) return;
    if (frameIndex >= VkContext::kFramesInFlight) {
        VKC_ERROR("VkDescriptorRing::BeginFrame: frame index %u out of range", frameIndex);
        return;
    }
    Slot& s = slots_[frameIndex];
    for (VkDescriptorPool p : s.pools) {
        const VkResult r = ctx.vkResetDescriptorPool_(ctx.device, p, 0);
        VK_CheckResult(ctx, r, "vkResetDescriptorPool");
    }
    s.cur = 0;
    s.setsInCur = 0;
    curSlot_ = frameIndex;
    began_ = true;
}

VkDescriptorSet VkDescriptorRing::Alloc(VkContext& ctx, VkDescriptorSetLayout layout)
{
    if (!inited_ || !began_ || layout == VK_NULL_HANDLE) return VK_NULL_HANDLE;
    Slot& s = slots_[curSlot_];

    // At most two tries: one in the pool at hand, which may be full in a way
    // the set count does not show (another layout used up a descriptor type),
    // and one in a fresh pool. A fresh pool that refuses is final.
    for (int attempt = 0; attempt < 2; ++attempt) {
        bool fresh = false;
        if (s.pools.empty() || s.setsInCur >= setsPerPool_) {
            const uint32_t next = s.pools.empty() ? 0 : s.cur + 1;
            if (next >= s.pools.size()) {
                VkDescriptorPoolCreateInfo ci{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
                ci.maxSets = setsPerPool_;
                ci.poolSizeCount = (uint32_t)sizes_.size();
                ci.pPoolSizes = sizes_.data();
                VkDescriptorPool pool = VK_NULL_HANDLE;
                if (!VK_CheckResult(ctx, ctx.vkCreateDescriptorPool_(ctx.device, &ci, nullptr, &pool),
                                    "vkCreateDescriptorPool"))
                    return VK_NULL_HANDLE;
                s.pools.push_back(pool);
            }
            s.cur = next;
            s.setsInCur = 0;
            fresh = true;
        } else {
            fresh = (s.setsInCur == 0);
        }

        VkDescriptorSetAllocateInfo ai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
        ai.descriptorPool = s.pools[s.cur];
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &layout;
        VkDescriptorSet set = VK_NULL_HANDLE;
        const VkResult r = ctx.vkAllocateDescriptorSets_(ctx.device, &ai, &set);
        if (r == VK_SUCCESS) {
            ++s.setsInCur;
            return set;
        }
        if ((r == VK_ERROR_OUT_OF_POOL_MEMORY || r == VK_ERROR_FRAGMENTED_POOL) && !fresh) {
            s.setsInCur = setsPerPool_;      // treat this pool as full and move on
            continue;
        }
        VK_CheckResult(ctx, r, "vkAllocateDescriptorSets (descriptor set does not fit a fresh pool)");
        return VK_NULL_HANDLE;
    }
    return VK_NULL_HANDLE;
}

uint32_t VkDescriptorRing::PoolCount(uint32_t frameIndex) const
{
    return frameIndex < VkContext::kFramesInFlight ? (uint32_t)slots_[frameIndex].pools.size() : 0;
}
