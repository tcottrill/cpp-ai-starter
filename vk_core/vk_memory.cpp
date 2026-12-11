// SPDX-License-Identifier: MIT
// vk_memory.cpp - the VMA allocator, buffers, VK_FindMemoryType and deferred
// destroy.
//
// This is the one file that compiles VMA's implementation. VMA gets every
// Vulkan entry point through the context's vkGetInstanceProcAddr /
// vkGetDeviceProcAddr (dynamic functions on, static off), so it never links
// a global vkXxx symbol either.
#include "vk_internal.h"

// A leaked allocation at shutdown is the user's bug, reported in the log by
// VkInternal_DestroyAllocator; VMA's default would assert and end the program.
#define VMA_ASSERT_LEAK(expr) ((void)0)
#define VMA_STATIC_VULKAN_FUNCTIONS 0
#define VMA_DYNAMIC_VULKAN_FUNCTIONS 1
#define VMA_IMPLEMENTATION

// Third-party code is not held to this module's warning level.
#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(push, 1)
#elif defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-parameter"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#pragma clang diagnostic ignored "-Wimplicit-fallthrough"
#pragma clang diagnostic ignored "-Wnullability-completeness"
#pragma clang diagnostic ignored "-Wnullability-extension"
#pragma clang diagnostic ignored "-Wsign-compare"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-variable"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wtype-limits"
#pragma GCC diagnostic ignored "-Wparentheses"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wclass-memaccess"
#endif

#include "third_party/vk_mem_alloc.h"

#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#elif defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

// ---------------------------------------------------------------- VkDeferredList

bool VkDeferredList::Empty() const
{
    return buffers.empty() && images.empty() && views.empty() && samplers.empty() &&
           pipelines.empty() && descriptorPools.empty();
}

template <typename T>
static void MoveAppend(std::vector<T>& to, std::vector<T>& from)
{
    to.insert(to.end(), from.begin(), from.end());
    from.clear();
}

void VkDeferredList::Append(VkDeferredList& other)
{
    MoveAppend(buffers, other.buffers);
    MoveAppend(images, other.images);
    MoveAppend(views, other.views);
    MoveAppend(samplers, other.samplers);
    MoveAppend(pipelines, other.pipelines);
    MoveAppend(descriptorPools, other.descriptorPools);
}

// ---------------------------------------------------------------- allocator

bool VkInternal_CreateAllocator(VkContext& ctx)
{
    VmaVulkanFunctions vf{};
    vf.vkGetInstanceProcAddr = ctx.vkGetInstanceProcAddr_;
    vf.vkGetDeviceProcAddr = ctx.vkGetDeviceProcAddr_;

    VmaAllocatorCreateInfo ai{};
    ai.physicalDevice = ctx.phys;
    ai.device = ctx.device;
    ai.instance = ctx.instance;
    ai.vulkanApiVersion = VK_API_VERSION_1_3;
    ai.pVulkanFunctions = &vf;

    VmaAllocator allocator = nullptr;
    if (!VK_CheckResult(ctx, vmaCreateAllocator(&ai, &allocator), "VK_Init: vmaCreateAllocator"))
        return false;
    ctx.impl->allocator = allocator;
    return true;
}

void VkInternal_DestroyAllocator(VkContext& ctx)
{
    if (!ctx.impl || !ctx.impl->allocator)
        return;
    const uint32_t live = VK_DebugLiveAllocationCount(ctx);
    if (live)
        VKC_ERROR("VK_Shutdown: %u VMA allocations still live (buffers or textures never destroyed)", live);
    vmaDestroyAllocator(ctx.impl->allocator);
    ctx.impl->allocator = nullptr;
}

uint32_t VK_DebugLiveAllocationCount(const VkContext& ctx)
{
    if (!ctx.impl || !ctx.impl->allocator)
        return 0;
    VmaTotalStatistics stats{};
    vmaCalculateStatistics(ctx.impl->allocator, &stats);
    return stats.total.statistics.allocationCount;
}

// ---------------------------------------------------------------- buffers

bool VK_CreateBuffer(VkContext& ctx, VkDeviceSize size, VkBufferUsageFlags usage, VkMemUse use, VkBufferRes& out)
{
    VK_DestroyBuffer(ctx, out);   // a live buffer in out is replaced, not leaked
    if (!ctx.impl || !ctx.impl->allocator) {
        VKC_ERROR("VK_CreateBuffer: context not initialized");
        return false;
    }
    if (size == 0) {
        VKC_ERROR("VK_CreateBuffer: size 0");
        return false;
    }

    VkBufferCreateInfo bi{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bi.size = size;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    // Host-visible memory is required coherent so callers write and read
    // `mapped` without flush or invalidate calls they would forget.
    VmaAllocationCreateInfo ai{};
    switch (use) {
    case VkMemUse::GpuOnly:
        ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        break;
    case VkMemUse::CpuToGpu:
        ai.usage = VMA_MEMORY_USAGE_AUTO;
        ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        ai.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        break;
    case VkMemUse::GpuToCpu:
        ai.usage = VMA_MEMORY_USAGE_AUTO;
        ai.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
        ai.requiredFlags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        ai.preferredFlags = VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        break;
    }

    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VmaAllocationInfo info{};
    const VkResult r = vmaCreateBuffer(ctx.impl->allocator, &bi, &ai, &buffer, &allocation, &info);
    if (r != VK_SUCCESS) {
        VK_CheckResult(ctx, r, "VK_CreateBuffer: vmaCreateBuffer");
        VKC_ERROR("VK_CreateBuffer: %llu bytes, usage 0x%x, memory use %d failed",
                  (unsigned long long)size, (unsigned)usage, (int)use);
        return false;
    }
    out.buffer = buffer;
    out.allocation = allocation;
    out.mapped = use == VkMemUse::GpuOnly ? nullptr : info.pMappedData;
    out.size = size;
    return true;
}

bool VkInternal_CreateImage(VkContext& ctx, const VkImageCreateInfo& info, VkImage& outImage, VmaAllocation& outAllocation)
{
    outImage = VK_NULL_HANDLE;
    outAllocation = nullptr;
    if (!ctx.impl || !ctx.impl->allocator)
        return false;
    VmaAllocationCreateInfo ai{};
    ai.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    const VkResult r = vmaCreateImage(ctx.impl->allocator, &info, &ai, &image, &allocation, nullptr);
    if (!VK_CheckResult(ctx, r, "vmaCreateImage"))
        return false;
    outImage = image;
    outAllocation = allocation;
    return true;
}

void VK_DestroyBuffer(VkContext& ctx, VkBufferRes& buf)
{
    VK_DeferDestroy(ctx, buf.buffer, buf.allocation);
    buf = VkBufferRes{};
}

uint32_t VK_FindMemoryType(const VkContext& ctx, uint32_t typeBits, VkMemoryPropertyFlags props)
{
    if (!ctx.phys || !ctx.vkGetPhysicalDeviceMemoryProperties_)
        return UINT32_MAX;
    VkPhysicalDeviceMemoryProperties mp{};
    ctx.vkGetPhysicalDeviceMemoryProperties_(ctx.phys, &mp);
    for (uint32_t i = 0; i < mp.memoryTypeCount; ++i)
        if ((typeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & props) == props)
            return i;
    return UINT32_MAX;
}

// ---------------------------------------------------------------- deferred destroy

namespace {

// Where an object goes once no open upload can reference it.
VkDeferredList* SettledTarget(VkContext& ctx)
{
    VkContextImpl& impl = *ctx.impl;
    if (impl.inFrame)
        return &impl.slotDeferred[ctx.frameIndex % VkContext::kFramesInFlight];
    // A new pending object needs both slots waited from now on.
    impl.pendingSlotsWaited = 0;
    return &impl.pending;
}

// Users' objects wait in uploadDeferred while an upload records; the
// module's own (staging, half-built textures) in uploadOwned.
VkDeferredList* Target(VkContext& ctx, bool owned)
{
    if (!ctx.impl)
        return nullptr;   // no device, so no object of it can exist
    if (ctx.impl->uploadRecording)
        return owned ? &ctx.impl->uploadOwned : &ctx.impl->uploadDeferred;
    return SettledTarget(ctx);
}

// One body for every overload: skip null, pick the list, append.
template <typename T>
void Defer(VkContext& ctx, bool owned, bool isNull, std::vector<T> VkDeferredList::*member, const T& value)
{
    if (isNull)
        return;
    if (VkDeferredList* l = Target(ctx, owned))
        (l->*member).push_back(value);
}

} // namespace

void VK_DeferDestroy(VkContext& ctx, VkBuffer buffer, VmaAllocation allocation)
{
    Defer(ctx, false, !buffer && !allocation, &VkDeferredList::buffers, VkDeferredList::Buffer{ buffer, allocation });
}

void VK_DeferDestroy(VkContext& ctx, VkImage image, VmaAllocation allocation)
{
    Defer(ctx, false, !image && !allocation, &VkDeferredList::images, VkDeferredList::Image{ image, allocation });
}

void VK_DeferDestroy(VkContext& ctx, VkImageView view) { Defer(ctx, false, !view, &VkDeferredList::views, view); }
void VK_DeferDestroy(VkContext& ctx, VkSampler sampler) { Defer(ctx, false, !sampler, &VkDeferredList::samplers, sampler); }
void VK_DeferDestroy(VkContext& ctx, VkPipeline pipeline) { Defer(ctx, false, !pipeline, &VkDeferredList::pipelines, pipeline); }
void VK_DeferDestroy(VkContext& ctx, VkDescriptorPool pool) { Defer(ctx, false, !pool, &VkDeferredList::descriptorPools, pool); }

void VkInternal_DeferOwned(VkContext& ctx, VkBuffer buffer, VmaAllocation allocation)
{
    Defer(ctx, true, !buffer && !allocation, &VkDeferredList::buffers, VkDeferredList::Buffer{ buffer, allocation });
}

void VkInternal_DeferOwned(VkContext& ctx, VkImage image, VmaAllocation allocation)
{
    Defer(ctx, true, !image && !allocation, &VkDeferredList::images, VkDeferredList::Image{ image, allocation });
}

void VkInternal_DeferOwned(VkContext& ctx, VkImageView view) { Defer(ctx, true, !view, &VkDeferredList::views, view); }
void VkInternal_DeferOwned(VkContext& ctx, VkSampler sampler) { Defer(ctx, true, !sampler, &VkDeferredList::samplers, sampler); }

void VkInternal_DestroyList(VkContext& ctx, VkDeferredList& list)
{
    if (list.Empty())
        return;
    if (!ctx.device) {
        list = VkDeferredList{};
        return;
    }
    // Users before what they use: pipelines and pools, then samplers and
    // views, then the images and buffers under them.
    for (VkPipeline p : list.pipelines)
        ctx.vkDestroyPipeline_(ctx.device, p, nullptr);
    for (VkDescriptorPool p : list.descriptorPools)
        ctx.vkDestroyDescriptorPool_(ctx.device, p, nullptr);
    for (VkSampler s : list.samplers)
        ctx.vkDestroySampler_(ctx.device, s, nullptr);
    for (VkImageView v : list.views)
        ctx.vkDestroyImageView_(ctx.device, v, nullptr);
    VmaAllocator allocator = ctx.impl ? ctx.impl->allocator : nullptr;
    for (const VkDeferredList::Image& i : list.images) {
        if (allocator)
            vmaDestroyImage(allocator, i.image, i.allocation);
        else if (i.image)
            ctx.vkDestroyImage_(ctx.device, i.image, nullptr);
    }
    for (const VkDeferredList::Buffer& b : list.buffers) {
        if (allocator)
            vmaDestroyBuffer(allocator, b.buffer, b.allocation);
        else if (b.buffer)
            ctx.vkDestroyBuffer_(ctx.device, b.buffer, nullptr);
    }
    list = VkDeferredList{};
}

void VkInternal_UploadCompleted(VkContext& ctx)
{
    VkContextImpl& impl = *ctx.impl;
    VkInternal_DestroyList(ctx, impl.uploadOwned);
    if (!impl.uploadDeferred.Empty())
        SettledTarget(ctx)->Append(impl.uploadDeferred);
}

void VkInternal_DrainSlot(VkContext& ctx, uint32_t slot)
{
    if (!ctx.impl || slot >= VkContext::kFramesInFlight)
        return;
    VkContextImpl& impl = *ctx.impl;
    VkInternal_DestroyList(ctx, impl.slotDeferred[slot]);
    impl.pendingSlotsWaited |= 1u << slot;
    const uint32_t all = (1u << VkContext::kFramesInFlight) - 1u;
    if (impl.pendingSlotsWaited == all) {
        VkInternal_DestroyList(ctx, impl.pending);
        impl.pendingSlotsWaited = 0;
    }
}

void VK_FlushDeferred(VkContext& ctx)
{
    if (!ctx.impl || !ctx.device)
        return;
    VkContextImpl& impl = *ctx.impl;
    // A failed wait means some work may still run; keep everything unless
    // the device is lost, when nothing runs any more.
    const VkResult r = ctx.vkQueueWaitIdle_(ctx.gfxQueue);
    if (r != VK_SUCCESS) {
        VK_CheckResult(ctx, r, "VK_FlushDeferred: vkQueueWaitIdle");
        if (!ctx.deviceLost)
            return;
    }
    VkInternal_DestroyList(ctx, impl.pending);
    impl.pendingSlotsWaited = 0;
    // The current slot's list may be referenced by the frame command buffer
    // still being recorded, which the queue wait does not cover.
    for (uint32_t s = 0; s < VkContext::kFramesInFlight; ++s)
        if (!(impl.inFrame && s == ctx.frameIndex % VkContext::kFramesInFlight))
            VkInternal_DestroyList(ctx, impl.slotDeferred[s]);
    if (impl.uploadRecording && !(impl.uploadOwned.Empty() && impl.uploadDeferred.Empty()))
        VKC_INFO("VK_FlushDeferred: an upload is open; its objects wait for its end");
}

void VkInternal_DestroyAllDeferred(VkContext& ctx)
{
    if (!ctx.impl)
        return;
    VkContextImpl& impl = *ctx.impl;
    VkInternal_DestroyList(ctx, impl.uploadDeferred);
    VkInternal_DestroyList(ctx, impl.uploadOwned);
    for (VkDeferredList& l : impl.slotDeferred)
        VkInternal_DestroyList(ctx, l);
    VkInternal_DestroyList(ctx, impl.pending);
    impl.pendingSlotsWaited = 0;
}
