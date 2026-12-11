// SPDX-License-Identifier: MIT
// vk_loader.cpp - log callback, run-time Vulkan loader and the function table
// that fills every ctx.vkXxx_ member.
//
// The loader library is opened at run time so a program needs no Vulkan SDK
// and no import library to build. Every other entry point comes through
// vkGetInstanceProcAddr / vkGetDeviceProcAddr into the context, so several
// contexts (even on different devices) never share a pointer.
#include "vk_internal.h"

#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <string>
#include <type_traits>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

// ---------------------------------------------------------------------------
// Logging. The callback pointer is the module's one piece of file-scope
// mutable state (process-wide, like the window module's).
// ---------------------------------------------------------------------------
static void (*s_logCallback)(int, const char*) = nullptr;

void VK_SetLogCallback(void (*cb)(int level, const char* message))
{
    s_logCallback = cb;
}

void VkCoreLog(int level, const char* fmt, ...)
{
    void (*cb)(int, const char*) = s_logCallback;
    if (!cb || !fmt)
        return;
    char buf[2048];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    cb(level, buf);
}

// ---------------------------------------------------------------------------
// Loader library
// ---------------------------------------------------------------------------
void* VkLoaderOpen()
{
#ifdef _WIN32
    return (void*)LoadLibraryA("vulkan-1.dll");
#else
    // The unversioned name exists only with the -dev package installed, so
    // the soname comes first.
    void* m = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!m)
        m = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    return m;
#endif
}

PFN_vkGetInstanceProcAddr VkLoaderGetInstanceProcAddr(void* module)
{
    if (!module)
        return nullptr;
#ifdef _WIN32
    FARPROC p = GetProcAddress((HMODULE)module, "vkGetInstanceProcAddr");
#else
    void* p = dlsym(module, "vkGetInstanceProcAddr");
#endif
    PFN_vkGetInstanceProcAddr fn = nullptr;
    static_assert(sizeof(fn) == sizeof(p), "function pointer size");
    std::memcpy(&fn, &p, sizeof(fn));   // no cast warning between pointer kinds
    return fn;
}

void VkLoaderClose(void* module)
{
    if (!module)
        return;
#ifdef _WIN32
    FreeLibrary((HMODULE)module);
#else
    dlclose(module);
#endif
}

// ---------------------------------------------------------------------------
// Function table
// ---------------------------------------------------------------------------
static_assert(std::is_standard_layout<VkContextFunctions>::value,
              "offsetof needs a standard-layout struct");

namespace {

struct FnEntry {
    const char* name;
    size_t      offset;     // into VkContextFunctions
    VkFnLevel   level;
    uint32_t    group;
    bool        required;
};

#define VKC_FN(lvl, grp, req, fn) { #fn, offsetof(VkContextFunctions, fn##_), VkFnLevel::lvl, grp, req }

const bool R = true;    // required: init fails without it
const bool O = false;   // optional: users null-check it

const FnEntry kFunctions[] = {
    VKC_FN(Global,   kVkFnCore, R, vkCreateInstance),

    VKC_FN(Instance, kVkFnCore, R, vkDestroyInstance),
    VKC_FN(Instance, kVkFnCore, R, vkEnumeratePhysicalDevices),
    VKC_FN(Instance, kVkFnCore, R, vkGetPhysicalDeviceProperties),
    VKC_FN(Instance, kVkFnCore, R, vkGetPhysicalDeviceFeatures),
    VKC_FN(Instance, kVkFnCore, R, vkGetPhysicalDeviceQueueFamilyProperties),
    VKC_FN(Instance, kVkFnCore, R, vkGetPhysicalDeviceMemoryProperties),
    VKC_FN(Instance, kVkFnCore, R, vkGetPhysicalDeviceImageFormatProperties),
    VKC_FN(Instance, kVkFnCore, R, vkEnumerateDeviceExtensionProperties),
    VKC_FN(Instance, kVkFnCore, R, vkCreateDevice),
    VKC_FN(Instance, kVkFnCore, R, vkGetDeviceProcAddr),
    // The texture builder falls back to one mip level without it.
    VKC_FN(Instance, kVkFnCore, O, vkGetPhysicalDeviceFormatProperties),

    VKC_FN(Instance, kVkFnSurface, R, vkGetPhysicalDeviceSurfaceSupportKHR),
    VKC_FN(Instance, kVkFnSurface, R, vkGetPhysicalDeviceSurfaceFormatsKHR),
    VKC_FN(Instance, kVkFnSurface, R, vkGetPhysicalDeviceSurfaceCapabilitiesKHR),
    VKC_FN(Instance, kVkFnSurface, R, vkGetPhysicalDeviceSurfacePresentModesKHR),
    VKC_FN(Instance, kVkFnSurface, R, vkDestroySurfaceKHR),

    // The layer still validates without our messenger; only the routing is lost.
    VKC_FN(Instance, kVkFnDebugUtils, O, vkCreateDebugUtilsMessengerEXT),
    VKC_FN(Instance, kVkFnDebugUtils, O, vkDestroyDebugUtilsMessengerEXT),

    VKC_FN(Device, kVkFnCore, R, vkDestroyDevice),
    VKC_FN(Device, kVkFnCore, R, vkGetDeviceQueue),
    VKC_FN(Device, kVkFnCore, R, vkDeviceWaitIdle),
    VKC_FN(Device, kVkFnCore, R, vkQueueWaitIdle),
    VKC_FN(Device, kVkFnCore, R, vkCreateImageView),
    VKC_FN(Device, kVkFnCore, R, vkDestroyImageView),
    VKC_FN(Device, kVkFnCore, R, vkCreateCommandPool),
    VKC_FN(Device, kVkFnCore, R, vkDestroyCommandPool),
    VKC_FN(Device, kVkFnCore, R, vkAllocateCommandBuffers),
    VKC_FN(Device, kVkFnCore, R, vkResetCommandPool),
    VKC_FN(Device, kVkFnCore, R, vkResetCommandBuffer),
    VKC_FN(Device, kVkFnCore, R, vkBeginCommandBuffer),
    VKC_FN(Device, kVkFnCore, R, vkEndCommandBuffer),
    VKC_FN(Device, kVkFnCore, R, vkCreateSemaphore),
    VKC_FN(Device, kVkFnCore, R, vkDestroySemaphore),
    VKC_FN(Device, kVkFnCore, R, vkCreateFence),
    VKC_FN(Device, kVkFnCore, R, vkDestroyFence),
    VKC_FN(Device, kVkFnCore, R, vkWaitForFences),
    VKC_FN(Device, kVkFnCore, R, vkResetFences),
    VKC_FN(Device, kVkFnCore, R, vkQueueSubmit2),
    VKC_FN(Device, kVkFnCore, R, vkCmdPipelineBarrier2),
    VKC_FN(Device, kVkFnCore, R, vkCmdBeginRendering),
    VKC_FN(Device, kVkFnCore, R, vkCmdEndRendering),
    VKC_FN(Device, kVkFnCore, R, vkCmdSetViewport),
    VKC_FN(Device, kVkFnCore, R, vkCmdSetScissor),
    VKC_FN(Device, kVkFnCore, R, vkCmdBindPipeline),
    VKC_FN(Device, kVkFnCore, R, vkCmdBindDescriptorSets),
    VKC_FN(Device, kVkFnCore, R, vkCmdBindVertexBuffers),
    VKC_FN(Device, kVkFnCore, R, vkCmdPushConstants),
    VKC_FN(Device, kVkFnCore, R, vkCmdDraw),
    VKC_FN(Device, kVkFnCore, R, vkCmdDrawIndexed),
    VKC_FN(Device, kVkFnCore, R, vkCmdBindIndexBuffer),
    VKC_FN(Device, kVkFnCore, R, vkCmdDrawIndirect),
    VKC_FN(Device, kVkFnCore, R, vkCmdSetDepthBias),
    VKC_FN(Device, kVkFnCore, R, vkCmdSetStencilReference),
    VKC_FN(Device, kVkFnCore, R, vkCmdClearAttachments),
    VKC_FN(Device, kVkFnCore, R, vkCmdCopyImage),
    VKC_FN(Device, kVkFnCore, R, vkCmdResolveImage),
    VKC_FN(Device, kVkFnCore, R, vkFlushMappedMemoryRanges),
    VKC_FN(Device, kVkFnCore, R, vkCreateDescriptorSetLayout),
    VKC_FN(Device, kVkFnCore, R, vkDestroyDescriptorSetLayout),
    VKC_FN(Device, kVkFnCore, R, vkCreateDescriptorPool),
    VKC_FN(Device, kVkFnCore, R, vkDestroyDescriptorPool),
    VKC_FN(Device, kVkFnCore, R, vkResetDescriptorPool),
    VKC_FN(Device, kVkFnCore, R, vkAllocateDescriptorSets),
    VKC_FN(Device, kVkFnCore, R, vkUpdateDescriptorSets),
    VKC_FN(Device, kVkFnCore, R, vkCreatePipelineLayout),
    VKC_FN(Device, kVkFnCore, R, vkDestroyPipelineLayout),
    VKC_FN(Device, kVkFnCore, R, vkCreateGraphicsPipelines),
    VKC_FN(Device, kVkFnCore, R, vkDestroyPipeline),
    VKC_FN(Device, kVkFnCore, R, vkCreateShaderModule),
    VKC_FN(Device, kVkFnCore, R, vkDestroyShaderModule),
    VKC_FN(Device, kVkFnCore, R, vkCreateBuffer),
    VKC_FN(Device, kVkFnCore, R, vkDestroyBuffer),
    VKC_FN(Device, kVkFnCore, R, vkGetBufferMemoryRequirements),
    VKC_FN(Device, kVkFnCore, R, vkAllocateMemory),
    VKC_FN(Device, kVkFnCore, R, vkFreeMemory),
    VKC_FN(Device, kVkFnCore, R, vkBindBufferMemory),
    VKC_FN(Device, kVkFnCore, R, vkMapMemory),
    VKC_FN(Device, kVkFnCore, R, vkUnmapMemory),
    VKC_FN(Device, kVkFnCore, R, vkCreateImage),
    VKC_FN(Device, kVkFnCore, R, vkDestroyImage),
    VKC_FN(Device, kVkFnCore, R, vkGetImageMemoryRequirements),
    VKC_FN(Device, kVkFnCore, R, vkBindImageMemory),
    VKC_FN(Device, kVkFnCore, R, vkCreateSampler),
    VKC_FN(Device, kVkFnCore, R, vkDestroySampler),
    VKC_FN(Device, kVkFnCore, R, vkCmdCopyBuffer),
    VKC_FN(Device, kVkFnCore, R, vkCmdCopyBufferToImage),
    VKC_FN(Device, kVkFnCore, R, vkCreatePipelineCache),
    VKC_FN(Device, kVkFnCore, R, vkDestroyPipelineCache),
    VKC_FN(Device, kVkFnCore, R, vkGetPipelineCacheData),
    // Optional: each serves one feature (readback, mips, GPU profiler) that
    // degrades on its own rather than failing the whole context.
    VKC_FN(Device, kVkFnCore, O, vkCmdCopyImageToBuffer),
    VKC_FN(Device, kVkFnCore, O, vkCmdBlitImage),
    VKC_FN(Device, kVkFnCore, O, vkCreateQueryPool),
    VKC_FN(Device, kVkFnCore, O, vkDestroyQueryPool),
    VKC_FN(Device, kVkFnCore, O, vkCmdWriteTimestamp),
    VKC_FN(Device, kVkFnCore, O, vkCmdResetQueryPool),
    VKC_FN(Device, kVkFnCore, O, vkGetQueryPoolResults),

    VKC_FN(Device, kVkFnSurface, R, vkCreateSwapchainKHR),
    VKC_FN(Device, kVkFnSurface, R, vkDestroySwapchainKHR),
    VKC_FN(Device, kVkFnSurface, R, vkGetSwapchainImagesKHR),
    VKC_FN(Device, kVkFnSurface, R, vkAcquireNextImageKHR),
    VKC_FN(Device, kVkFnSurface, R, vkQueuePresentKHR),

    VKC_FN(Device, kVkFnHdrMetadata, O, vkSetHdrMetadataEXT),
};

#undef VKC_FN

} // namespace

bool VkLoadFunctions(VkContext& ctx, VkFnLevel level, uint32_t groups)
{
    unsigned char* base = reinterpret_cast<unsigned char*>(static_cast<VkContextFunctions*>(&ctx));
    std::string missing;

    for (const FnEntry& e : kFunctions) {
        if (e.level != level || (e.group & groups) == 0)
            continue;

        PFN_vkVoidFunction fn = nullptr;
        switch (level) {
        case VkFnLevel::Global:
            fn = ctx.vkGetInstanceProcAddr_ ? ctx.vkGetInstanceProcAddr_(VK_NULL_HANDLE, e.name) : nullptr;
            break;
        case VkFnLevel::Instance:
            fn = (ctx.vkGetInstanceProcAddr_ && ctx.instance) ? ctx.vkGetInstanceProcAddr_(ctx.instance, e.name) : nullptr;
            break;
        case VkFnLevel::Device:
            fn = (ctx.vkGetDeviceProcAddr_ && ctx.device) ? ctx.vkGetDeviceProcAddr_(ctx.device, e.name) : nullptr;
            break;
        }

        // Every PFN type has the size of PFN_vkVoidFunction; memcpy writes the
        // member without going through a pointer of the wrong function type.
        std::memcpy(base + e.offset, &fn, sizeof(fn));

        if (!fn && e.required) {
            if (!missing.empty())
                missing += ", ";
            missing += e.name;
        }
    }

    if (!missing.empty()) {
        const char* what = level == VkFnLevel::Device ? "device" : level == VkFnLevel::Instance ? "instance" : "global";
        VKC_ERROR("VK_Init: required %s entry points missing: %s", what, missing.c_str());
        return false;
    }
    return true;
}
