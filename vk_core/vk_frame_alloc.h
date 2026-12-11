// SPDX-License-Identifier: MIT
// vk_frame_alloc.h - per-frame helpers: a bump arena over host-visible buffers
// and a descriptor-set ring. Both keep one slot per frame in flight, so the
// owner calls BeginFrame(ctx, frameIndex) right after VK_BeginFrame (whose
// fence wait proves the GPU is done with that slot) and nothing here waits.
//
// Both are plain structs; the owner keeps them next to the context and calls
// Shutdown before VK_Shutdown. Single owner thread, like the context.
#pragma once

#include <cstdint>
#include <vector>

#include "vk_core.h"

// -----------------------------------------------------------------------------
// Arena arithmetic. Pure functions, split out so the offset, alignment and
// growth rules are testable without a GPU.
// -----------------------------------------------------------------------------

// Rounds v up to a multiple of align (0 counts as 1). Any alignment works;
// powers of two take the mask path. Returns UINT64_MAX when the result would
// not fit in 64 bits.
inline VkDeviceSize VkArenaAlignUp(VkDeviceSize v, VkDeviceSize align)
{
    if (align <= 1) return v;
    if ((align & (align - 1)) == 0) {
        const VkDeviceSize add = align - 1;
        if (v > UINT64_MAX - add) return UINT64_MAX;
        return (v + add) & ~add;
    }
    const VkDeviceSize rem = v % align;
    if (rem == 0) return v;
    if (v > UINT64_MAX - (align - rem)) return UINT64_MAX;
    return v + (align - rem);
}

// True when `size` bytes fit at the next `align` boundary at or after `offset`
// inside `capacity`; outStart then holds that boundary. Overflow-safe.
inline bool VkArenaFits(VkDeviceSize offset, VkDeviceSize capacity, VkDeviceSize size, VkDeviceSize align,
                        VkDeviceSize& outStart)
{
    const VkDeviceSize start = VkArenaAlignUp(offset, align);
    if (start == UINT64_MAX || start > capacity) return false;
    if (size > capacity - start) return false;
    outStart = start;
    return true;
}

// Capacity after growth: current capacity doubled until it holds `needed`.
// A fresh buffer starts at offset 0, so `needed` is size plus the alignment
// slack the caller asks for. 0 when it would overflow.
inline VkDeviceSize VkArenaGrownCapacity(VkDeviceSize capacity, VkDeviceSize needed)
{
    VkDeviceSize c = capacity ? capacity : 1;
    while (c < needed) {
        if (c > UINT64_MAX / 2) return 0;
        c *= 2;
    }
    return c;
}

// -----------------------------------------------------------------------------
// VkFrameArena. One host-visible (CpuToGpu, persistently mapped) buffer per
// frame slot, filled by moving a write head. BeginFrame puts that slot's head
// back to 0. When a request does not fit, the slot's buffer is replaced by one
// at least twice as large and the old one goes through VK_DeferDestroy, so
// ranges handed out earlier in the frame stay valid (each carries its own
// `buffer`) until the slot's fence has been waited. Capacity is kept for later
// frames.
// -----------------------------------------------------------------------------
struct VkArenaAlloc {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceSize offset = 0;
    void* ptr = nullptr;            // mapped address of the range; null on failure
};

struct VkFrameArena {
    // initialBytes of 0 means 256. False (logged) on failure or when already
    // initialized; nothing is left behind.
    bool Init(VkContext& ctx, VkBufferUsageFlags usage, VkDeviceSize initialBytes);
    // Deferred release of both buffers. Safe on an arena that is not initialized.
    void Shutdown(VkContext& ctx);
    // Resets that slot's write head and makes it the slot Alloc uses. A
    // frameIndex outside 0..kFramesInFlight-1 is refused (logged).
    void BeginFrame(VkContext& ctx, uint32_t frameIndex);
    // `align` 0 is treated as 1; the returned offset is a multiple of it.
    // ptr is null on failure, before any BeginFrame, and after Shutdown. A
    // size of 0 is treated as 1.
    VkArenaAlloc Alloc(VkContext& ctx, VkDeviceSize size, VkDeviceSize align);

    // Current capacity and write head of a slot (0 when not initialized).
    VkDeviceSize Capacity(uint32_t frameIndex) const;
    VkDeviceSize Offset(uint32_t frameIndex) const;

private:
    VkBufferUsageFlags usage_ = 0;
    VkBufferRes buf_[VkContext::kFramesInFlight];
    VkDeviceSize head_[VkContext::kFramesInFlight] = {};
    uint32_t cur_ = 0;
    bool began_ = false;
    bool inited_ = false;
};

// -----------------------------------------------------------------------------
// VkDescriptorRing. Per frame slot, a chain of descriptor pools that is reset
// (never destroyed) by BeginFrame, so a steady frame allocates sets with no
// pool creation at all. Alloc takes the next set from the current pool and
// moves to the next pool, creating it when the chain ends, once the current
// one has setsPerPool sets or the driver reports it out of room. The pools
// are created without FREE_DESCRIPTOR_SET: sets are never freed one by one.
// -----------------------------------------------------------------------------
struct VkDescriptorRing {
    // sizes: the descriptor counts of ONE pool (copied). sizeCount and
    // setsPerPool must be above 0. False (logged) on bad input or when already
    // initialized. Creates no pool yet.
    bool Init(VkContext& ctx, const VkDescriptorPoolSize* sizes, uint32_t sizeCount, uint32_t setsPerPool);
    // Deferred release of every pool. Safe on a ring that is not initialized.
    void Shutdown(VkContext& ctx);
    // Resets that slot's pools and makes it the slot Alloc uses. A frameIndex
    // outside 0..kFramesInFlight-1 is refused (logged).
    void BeginFrame(VkContext& ctx, uint32_t frameIndex);
    // VK_NULL_HANDLE (logged) before any BeginFrame, after Shutdown, when a
    // pool cannot be created, or when the layout needs more than a fresh pool
    // holds.
    VkDescriptorSet Alloc(VkContext& ctx, VkDescriptorSetLayout layout);

    // Pools the slot owns now.
    uint32_t PoolCount(uint32_t frameIndex) const;

private:
    struct Slot {
        std::vector<VkDescriptorPool> pools;
        uint32_t cur = 0;            // pool in use
        uint32_t setsInCur = 0;      // sets taken from it since the last reset
    };
    std::vector<VkDescriptorPoolSize> sizes_;
    uint32_t setsPerPool_ = 0;
    Slot slots_[VkContext::kFramesInFlight];
    uint32_t curSlot_ = 0;
    bool began_ = false;
    bool inited_ = false;
};
