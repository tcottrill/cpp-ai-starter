// SPDX-License-Identifier: MIT
// vk_core.h - the one header users include. Every module header includes
// vk_vulkan.h, so VK_NO_PROTOTYPES is always set before the Vulkan header is
// read: every Vulkan call goes through a ctx.vkXxx_ member loaded at run time.
//
// Threading: one owner thread per context. Several contexts may be alive at
// once. A context must not be copied or moved while it is initialized (the
// validation callback holds its address).
#pragma once

#include <cstdint>
#include <vector>

#include "vk_vulkan.h"
#include "vk_present_policy.h"
#include "vk_format_pipelines.h"

// From the window module (sys_window.h). Forward-declared so users of this
// header need not include it.
class IPresentSurface;

// Module-private state (vk_internal.h). Users never touch it.
struct VkContextImpl;

// VMA's allocation handle, declared exactly as VMA's own VK_DEFINE_HANDLE
// does (a repeated identical typedef is legal), so users need not include
// vk_mem_alloc.h and code that does include it still compiles.
typedef struct VmaAllocation_T* VmaAllocation;

// -----------------------------------------------------------------------------
// Logging. Process-wide, like Window_SetLogCallback. Levels: 0 info,
// 1 warning, 2 error. With no callback set the module is silent.
// -----------------------------------------------------------------------------
void VK_SetLogCallback(void (*cb)(int level, const char* message));

// -----------------------------------------------------------------------------
// Init settings.
// -----------------------------------------------------------------------------
enum class VkSdrSurfacePref { Srgb, Unorm };

// The format of the float scene image the screen pass draws into while HDR
// output is active (see the HDR section below).
constexpr VkFormat kVkHdrSceneFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

struct VkInitInfo {
    IPresentSurface* surface = nullptr;   // null = headless: no swapchain, no frame API
    const char* appName = "vk_core app";
    bool  validation = false;             // layer + debug utils when installed
    bool  vsync = true;
    VkPresentPref presentPref = VkPresentPref::Strict;     // see vk_present_policy.h
    VkSdrSurfacePref sdrSurface = VkSdrSurfacePref::Srgb;  // or Unorm
    VkFormat screenDepthFormat = VK_FORMAT_UNDEFINED;      // UNDEFINED = no depth
    uint32_t screenSamples = 1;           // 1, 2, 4, 8; clamped to the device limit
    const char* pipelineCachePath = nullptr; // UTF-8; null = no cache file
    int   hdrRequest = 0;                 // 0 off, 1 auto, 2 on, 3 test
    // The HDR encode levels the context starts with (ctx.hdrPaperWhite and
    // friends), clamped as VK_SetHdrLevels / VK_SetHdrSdrTone clamp them, so a
    // program need not call the setters after VK_Init.
    float hdrPaperWhite = 200.0f;         // nits that scene value 1.0 maps to
    float hdrPeak = 1000.0f;              // nits passed unchanged (capped at the display max)
    float hdrHeadroom = 1.0f;             // ceiling = peak in use * this (>= 1)
    int   hdrSdrTone = 1;                 // hdr::kToneSrgb (0) / hdr::kToneGamma22 (1)

    // Device features and extensions a renderer needs beyond the module's
    // own. Each feature set to VK_TRUE here is enabled when the device has it,
    // silently left off when it does not; ctx.features says what was enabled.
    // Each extension name is enabled when the device lists it (one info line
    // for one it does not); VK_DeviceExtensionEnabled says which were. The
    // module does not load an extension's functions: fetch them with
    // ctx.vkGetDeviceProcAddr_. An extension that needs a feature structure
    // in the device create chain is not supported this way. List an
    // extension's dependencies too: the module does not add them. If
    // vkCreateDevice fails while any of these extensions or features is on,
    // VK_Init logs one warning and tries once more with none of them (the
    // module's own stay), so they are dropped together, never one by one;
    // ctx.features and VK_DeviceExtensionEnabled then say so. The array must
    // stay valid during VK_Init only.
    VkPhysicalDeviceFeatures optionalFeatures{};
    const char* const* optionalDeviceExtensions = nullptr;
    uint32_t optionalDeviceExtensionCount = 0;
};

// -----------------------------------------------------------------------------
// Function pointers. Loaded by VK_Init from one table (vk_loader.cpp) and
// reached as ctx.vkXxx_ because VkContext derives from this struct. Kept as a
// separate plain struct so the loader can address the members by offsetof.
//
// Optional entries (null-check before use): vkCmdBlitImage_,
// vkGetPhysicalDeviceFormatProperties_, vkCmdCopyImageToBuffer_, the five
// timestamp-query entries, vkSetHdrMetadataEXT_ and the two debug-utils
// entries. Surface and swapchain entries are null on a headless context.
// -----------------------------------------------------------------------------
struct VkContextFunctions {
    // Global and instance level
    PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr_ = nullptr;
    PFN_vkCreateInstance vkCreateInstance_ = nullptr;
    PFN_vkDestroyInstance vkDestroyInstance_ = nullptr;
    PFN_vkEnumeratePhysicalDevices vkEnumeratePhysicalDevices_ = nullptr;
    PFN_vkGetPhysicalDeviceProperties vkGetPhysicalDeviceProperties_ = nullptr;
    PFN_vkGetPhysicalDeviceFeatures vkGetPhysicalDeviceFeatures_ = nullptr;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties vkGetPhysicalDeviceQueueFamilyProperties_ = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceMemoryProperties_ = nullptr;
    PFN_vkGetPhysicalDeviceFormatProperties vkGetPhysicalDeviceFormatProperties_ = nullptr;
    PFN_vkGetPhysicalDeviceImageFormatProperties vkGetPhysicalDeviceImageFormatProperties_ = nullptr;
    PFN_vkEnumerateDeviceExtensionProperties vkEnumerateDeviceExtensionProperties_ = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceSupportKHR vkGetPhysicalDeviceSurfaceSupportKHR_ = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR vkGetPhysicalDeviceSurfaceFormatsKHR_ = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR vkGetPhysicalDeviceSurfaceCapabilitiesKHR_ = nullptr;
    PFN_vkGetPhysicalDeviceSurfacePresentModesKHR vkGetPhysicalDeviceSurfacePresentModesKHR_ = nullptr;
    PFN_vkDestroySurfaceKHR vkDestroySurfaceKHR_ = nullptr;
    PFN_vkCreateDebugUtilsMessengerEXT vkCreateDebugUtilsMessengerEXT_ = nullptr;
    PFN_vkDestroyDebugUtilsMessengerEXT vkDestroyDebugUtilsMessengerEXT_ = nullptr;
    PFN_vkCreateDevice vkCreateDevice_ = nullptr;
    PFN_vkGetDeviceProcAddr vkGetDeviceProcAddr_ = nullptr;

    // Device level
    PFN_vkDestroyDevice vkDestroyDevice_ = nullptr;
    PFN_vkGetDeviceQueue vkGetDeviceQueue_ = nullptr;
    PFN_vkDeviceWaitIdle vkDeviceWaitIdle_ = nullptr;
    PFN_vkQueueWaitIdle vkQueueWaitIdle_ = nullptr;

    PFN_vkCreateSwapchainKHR vkCreateSwapchainKHR_ = nullptr;
    PFN_vkDestroySwapchainKHR vkDestroySwapchainKHR_ = nullptr;
    PFN_vkGetSwapchainImagesKHR vkGetSwapchainImagesKHR_ = nullptr;
    PFN_vkAcquireNextImageKHR vkAcquireNextImageKHR_ = nullptr;
    PFN_vkQueuePresentKHR vkQueuePresentKHR_ = nullptr;

    PFN_vkCreateImageView vkCreateImageView_ = nullptr;
    PFN_vkDestroyImageView vkDestroyImageView_ = nullptr;

    PFN_vkCreateCommandPool vkCreateCommandPool_ = nullptr;
    PFN_vkDestroyCommandPool vkDestroyCommandPool_ = nullptr;
    PFN_vkAllocateCommandBuffers vkAllocateCommandBuffers_ = nullptr;
    PFN_vkResetCommandPool vkResetCommandPool_ = nullptr;
    PFN_vkResetCommandBuffer vkResetCommandBuffer_ = nullptr;
    PFN_vkBeginCommandBuffer vkBeginCommandBuffer_ = nullptr;
    PFN_vkEndCommandBuffer vkEndCommandBuffer_ = nullptr;

    PFN_vkCreateSemaphore vkCreateSemaphore_ = nullptr;
    PFN_vkDestroySemaphore vkDestroySemaphore_ = nullptr;
    PFN_vkCreateFence vkCreateFence_ = nullptr;
    PFN_vkDestroyFence vkDestroyFence_ = nullptr;
    PFN_vkWaitForFences vkWaitForFences_ = nullptr;
    PFN_vkResetFences vkResetFences_ = nullptr;

    PFN_vkQueueSubmit2 vkQueueSubmit2_ = nullptr;

    PFN_vkCmdPipelineBarrier2 vkCmdPipelineBarrier2_ = nullptr;
    PFN_vkCmdBeginRendering vkCmdBeginRendering_ = nullptr;
    PFN_vkCmdEndRendering vkCmdEndRendering_ = nullptr;
    PFN_vkCmdSetViewport vkCmdSetViewport_ = nullptr;
    PFN_vkCmdSetScissor vkCmdSetScissor_ = nullptr;
    PFN_vkCmdBindPipeline vkCmdBindPipeline_ = nullptr;
    PFN_vkCmdBindDescriptorSets vkCmdBindDescriptorSets_ = nullptr;
    PFN_vkCmdBindVertexBuffers vkCmdBindVertexBuffers_ = nullptr;
    PFN_vkCmdPushConstants vkCmdPushConstants_ = nullptr;
    PFN_vkCmdDraw vkCmdDraw_ = nullptr;

    // 3D additions (spec 5.2)
    PFN_vkCmdDrawIndexed vkCmdDrawIndexed_ = nullptr;
    PFN_vkCmdBindIndexBuffer vkCmdBindIndexBuffer_ = nullptr;
    PFN_vkCmdDrawIndirect vkCmdDrawIndirect_ = nullptr;
    PFN_vkCmdSetDepthBias vkCmdSetDepthBias_ = nullptr;
    PFN_vkCmdSetStencilReference vkCmdSetStencilReference_ = nullptr;
    PFN_vkCmdClearAttachments vkCmdClearAttachments_ = nullptr;
    PFN_vkCmdCopyImage vkCmdCopyImage_ = nullptr;
    PFN_vkCmdResolveImage vkCmdResolveImage_ = nullptr;
    PFN_vkFlushMappedMemoryRanges vkFlushMappedMemoryRanges_ = nullptr;

    PFN_vkCreateDescriptorSetLayout vkCreateDescriptorSetLayout_ = nullptr;
    PFN_vkDestroyDescriptorSetLayout vkDestroyDescriptorSetLayout_ = nullptr;
    PFN_vkCreateDescriptorPool vkCreateDescriptorPool_ = nullptr;
    PFN_vkDestroyDescriptorPool vkDestroyDescriptorPool_ = nullptr;
    PFN_vkResetDescriptorPool vkResetDescriptorPool_ = nullptr;
    PFN_vkAllocateDescriptorSets vkAllocateDescriptorSets_ = nullptr;
    PFN_vkUpdateDescriptorSets vkUpdateDescriptorSets_ = nullptr;

    PFN_vkCreatePipelineLayout vkCreatePipelineLayout_ = nullptr;
    PFN_vkDestroyPipelineLayout vkDestroyPipelineLayout_ = nullptr;
    PFN_vkCreateGraphicsPipelines vkCreateGraphicsPipelines_ = nullptr;
    PFN_vkDestroyPipeline vkDestroyPipeline_ = nullptr;

    PFN_vkCreateShaderModule vkCreateShaderModule_ = nullptr;
    PFN_vkDestroyShaderModule vkDestroyShaderModule_ = nullptr;

    PFN_vkCreateBuffer vkCreateBuffer_ = nullptr;
    PFN_vkDestroyBuffer vkDestroyBuffer_ = nullptr;
    PFN_vkGetBufferMemoryRequirements vkGetBufferMemoryRequirements_ = nullptr;
    PFN_vkAllocateMemory vkAllocateMemory_ = nullptr;
    PFN_vkFreeMemory vkFreeMemory_ = nullptr;
    PFN_vkBindBufferMemory vkBindBufferMemory_ = nullptr;
    PFN_vkMapMemory vkMapMemory_ = nullptr;
    PFN_vkUnmapMemory vkUnmapMemory_ = nullptr;

    PFN_vkCreateImage vkCreateImage_ = nullptr;
    PFN_vkDestroyImage vkDestroyImage_ = nullptr;
    PFN_vkGetImageMemoryRequirements vkGetImageMemoryRequirements_ = nullptr;
    PFN_vkBindImageMemory vkBindImageMemory_ = nullptr;

    PFN_vkCreateSampler vkCreateSampler_ = nullptr;
    PFN_vkDestroySampler vkDestroySampler_ = nullptr;

    PFN_vkCmdCopyBuffer vkCmdCopyBuffer_ = nullptr;
    PFN_vkCmdCopyBufferToImage vkCmdCopyBufferToImage_ = nullptr;

    PFN_vkCreatePipelineCache vkCreatePipelineCache_ = nullptr;
    PFN_vkDestroyPipelineCache vkDestroyPipelineCache_ = nullptr;
    PFN_vkGetPipelineCacheData vkGetPipelineCacheData_ = nullptr;

    // Optional: a driver without them costs one feature, not the context.
    PFN_vkCmdCopyImageToBuffer vkCmdCopyImageToBuffer_ = nullptr;  // readback
    PFN_vkCmdBlitImage vkCmdBlitImage_ = nullptr;                  // mip cascade
    PFN_vkCreateQueryPool vkCreateQueryPool_ = nullptr;            // GPU profiler
    PFN_vkDestroyQueryPool vkDestroyQueryPool_ = nullptr;
    PFN_vkCmdWriteTimestamp vkCmdWriteTimestamp_ = nullptr;
    PFN_vkCmdResetQueryPool vkCmdResetQueryPool_ = nullptr;
    PFN_vkGetQueryPoolResults vkGetQueryPoolResults_ = nullptr;
    PFN_vkSetHdrMetadataEXT vkSetHdrMetadataEXT_ = nullptr;        // only when the device has it
};

// -----------------------------------------------------------------------------
// VkContext. Public handles as in the two programs this module was extracted
// from; everything users
// must not touch lives behind impl (the swapchain handle, its images and views
// included: draw through the frame API and VK_FrameTargetView; readback and
// capture code reaches the images through VK_SwapchainImage).
// -----------------------------------------------------------------------------
struct VkContext : VkContextFunctions {
    // constexpr: existing subsystems size arrays with it.
    static constexpr uint32_t kFramesInFlight = 2;

    // Not copyable: a copy would share the device and impl, and the second
    // VK_Shutdown would destroy them twice. Move stays, so VK_Init and
    // VK_Shutdown can reset with ctx = VkContext{}. Do not move a live
    // context either: the validation messenger holds its address.
    VkContext() = default;
    VkContext(const VkContext&) = delete;
    VkContext& operator=(const VkContext&) = delete;
    VkContext(VkContext&&) = default;
    VkContext& operator=(VkContext&&) = default;

    // Core handles
    VkInstance       instance = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkDevice         device = VK_NULL_HANDLE;
    VkSurfaceKHR     surface = VK_NULL_HANDLE;   // null when headless

    // Queues. One graphics queue that also presents; presentQueue is null
    // on a headless context.
    uint32_t gfxQueueFamily = 0;
    VkQueue  gfxQueue = VK_NULL_HANDLE;
    VkQueue  presentQueue = VK_NULL_HANDLE;

    // Per frame slot
    uint32_t frameIndex = 0;
    VkCommandPool                cmdPool = VK_NULL_HANDLE;
    // kFramesInFlight entries. A slot's entry is replaced when VK_BeginFrame
    // recovers a stale frame on it (see "Re-entry" below): use VkFrame::cmd.
    std::vector<VkCommandBuffer> cmdBuffers;
    VkSemaphore imageAvailable[kFramesInFlight]{};
    VkFence     inFlight[kFramesInFlight]{};            // created signalled

    // Upload (staging) objects
    VkCommandPool   uploadPool = VK_NULL_HANDLE;
    VkCommandBuffer uploadCmd = VK_NULL_HANDLE;
    VkFence         uploadFence = VK_NULL_HANDLE;       // created unsignalled

    VkPipelineCache pipelineCache = VK_NULL_HANDLE;

    // Swapchain and frame target (windowed contexts; UNDEFINED / 0 headless).
    //
    // sdrFormat: the 8-bit surface format chosen at VK_Init from
    //   VkInitInfo::sdrSurface (B8G8R8A8 or R8G8B8A8, _SRGB or _UNORM). It never
    //   changes for the life of the context, so offscreen targets and pipelines
    //   built against it stay valid across recreates.
    // swapchainFormat / swapchainColorSpace: what the swapchain really uses.
    // frameFormat: the format the screen pass draws into (the swapchain's, or
    //   the float scene image's while HDR output is active).
    // swapchainExtent: 0 x 0 until the first swapchain exists (a window
    //   minimized at VK_Init).
    // swapchainTransferSrc: the surface allows TRANSFER_SRC on swapchain images
    //   and the core added it (queried, never assumed); readback needs it.
    VkFormat         sdrFormat = VK_FORMAT_UNDEFINED;
    VkFormat         frameFormat = VK_FORMAT_UNDEFINED;
    VkFormat         swapchainFormat = VK_FORMAT_UNDEFINED;
    VkColorSpaceKHR  swapchainColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    VkExtent2D       swapchainExtent{ 0, 0 };
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    bool             swapchainTransferSrc = false;

    // Screen pass attachments, after clamping to what the device supports:
    // screenDepthFormat is UNDEFINED when there is no depth attachment (or the
    // requested format is not a depth attachment format); screenSamples is a
    // power of two no higher than maxSamples.
    VkFormat screenDepthFormat = VK_FORMAT_UNDEFINED;
    uint32_t screenSamples = 1;

    // HDR10 output (see the HDR section below and hdr_math.h). Read-only for
    // users; change them through the VK_SetHdr* calls.
    //
    // hdrRequest: 0 off, 1 auto, 2 on, 3 test (hdr::Mode). Seeded from
    //   VkInitInfo::hdrRequest, changed by VK_SetHdrRequest, read when a
    //   swapchain is created; hdrRequestApplied is the value the current
    //   swapchain was built with.
    // hdrAvailable / hdrActive: recomputed at every swapchain creation.
    //   Available = the request can be met here; active = it is. A failure
    //   while setting it up (encode pass, scene image, HDR10 swapchain create)
    //   falls back to SDR with one log line and leaves both false. While
    //   active, the screen pass draws into the float scene image
    //   (frameFormat == kVkHdrSceneFormat) and VK_EndFrame encodes it into
    //   the swapchain image.
    // hdrSdrSwapchain: test mode. hdrActive is true and the frame goes through
    //   the scene image, but the swapchain is the SDR one (sdrFormat) and the
    //   encode pass copies values through: the picture is the SDR picture.
    // displayHdr*: what the surface reported for its display at the last
    //   swapchain creation (IPresentSurface::QueryDisplayHdr); displayMaxNits
    //   is 0 when unknown.
    // hdrPaperWhite / hdrPeak / hdrHeadroom / hdrSdrTone: the encode levels,
    //   seeded from VkInitInfo by VK_Init and changed by VK_SetHdrLevels /
    //   VK_SetHdrSdrTone; read by every frame's encode.
    // hdrMetaCeiling / hdrMetaPaperWhite: the levels the last HDR10 metadata
    //   carried; the metadata is sent again only when the levels move.
    int   hdrRequest = 0;
    int   hdrRequestApplied = 0;
    bool  hdrAvailable = false;
    bool  hdrActive = false;
    bool  hdrSdrSwapchain = false;
    bool  displayHdrKnown = false;
    bool  displayHdrEnabled = false;
    float displayMaxNits = 0.0f;
    float hdrPaperWhite = 200.0f;   // nits that scene value 1.0 maps to
    float hdrPeak = 1000.0f;        // nits passed unchanged (capped at the display max)
    float hdrHeadroom = 1.0f;       // ceiling = peak in use * this (>= 1)
    int   hdrSdrTone = 1;           // hdr::kToneSrgb (0) / hdr::kToneGamma22 (1)
    float hdrMetaCeiling = 0.0f;
    float hdrMetaPaperWhite = 0.0f;

    // The attachments of the pass open right now, for choosing pipelines (see
    // VK_ActivePipelineKey). Set by whoever opens a pass (the screen pass
    // functions; a program's own offscreen pass sets them too) and reset to
    // UNDEFINED / UNDEFINED / 0 when it closes.
    VkFormat activeColorFormat = VK_FORMAT_UNDEFINED;
    VkFormat activeDepthFormat = VK_FORMAT_UNDEFINED;
    uint32_t activeSamples = 0;

    // What VK_Init found and enabled.
    // The 1.0 features actually enabled: the module's own (samplerAnisotropy,
    // fillModeNonSolid, depthClamp, wideLines) and VkInitInfo::optionalFeatures,
    // each only where the device has it.
    VkPhysicalDeviceFeatures features{};
    uint32_t maxSamples = 1;               // highest colour+depth framebuffer sample count
    float    maxAnisotropy = 1.0f;         // 1 when samplerAnisotropy is not enabled
    bool     headless = false;             // VkInitInfo::surface was null

    // Errors. deviceLost latches in VK_CheckResult; recovery is VK_Shutdown +
    // VK_Init.
    //
    // validationEnabled: the layer is on AND our messenger exists, so the
    // counts below are meaningful.
    // validationErrorCount / validationWarningCount: messenger messages of
    // ERROR / WARNING severity whose type is VALIDATION or PERFORMANCE.
    // GENERAL-type messages (the loader, e.g. about a broken implicit layer
    // another program registered) are logged but never counted: they describe
    // the machine, not this program's use of the API. Both counts are the
    // only fields VK_Shutdown keeps, so a test can read them afterwards,
    // teardown messages included; VK_Init resets them.
    bool     deviceLost = false;
    bool     validationEnabled = false;
    uint32_t validationErrorCount = 0;
    uint32_t validationWarningCount = 0;

    VkContextImpl* impl = nullptr;
};

// -----------------------------------------------------------------------------
// Lifetime.
//
// VK_Init fails (and logs) on a context that is in use. On failure the
// context is left fully reset. After VK_Shutdown the same struct can be
// initialized again; VK_Shutdown on a reset context does nothing.
// -----------------------------------------------------------------------------
bool VK_Init(VkContext& ctx, const VkInitInfo& info);
void VK_Shutdown(VkContext& ctx);

// Logs a failed result with the operation name and latches ctx.deviceLost on
// VK_ERROR_DEVICE_LOST. Returns true on VK_SUCCESS.
bool VK_CheckResult(VkContext& ctx, VkResult result, const char* operation);

// True when the device extension `name` was enabled at VK_Init: one of
// VkInitInfo::optionalDeviceExtensions the device listed, or one the module
// enables itself (VK_KHR_swapchain on a windowed context, VK_EXT_hdr_metadata
// where offered). False for null or on a context that is not initialized.
bool VK_DeviceExtensionEnabled(const VkContext& ctx, const char* name);

// -----------------------------------------------------------------------------
// Frame API. One frame path:
//
//   VkFrame f;
//   if (VK_BeginFrame(ctx, f) == VkFrameStatus::Ok) {
//       ... offscreen passes ...
//       VK_BeginScreenPass(ctx, f, info);   // or VK_EnsureScreenPass (lazy)
//       ... draws ...
//       VK_EndScreenPass(ctx, f);
//       VK_EndFrame(ctx, f);
//   }
//
// VK_BeginFrame: honours a pending recreate, waits this frame slot's fence,
// destroys what was deferred on the slot, acquires an image, resets this
// slot's command buffer (never the pool) and begins it. It opens no pass.
// Returns Skipped (record nothing, call nothing else this frame) for a
// headless context, a minimized window (zero drawable size; returns at once),
// an OUT_OF_DATE acquire (the swapchain is recreated first), or a failure that
// abandoned the frame; DeviceLost once ctx.deviceLost is latched. A frame
// still open (a missed VK_EndFrame) is abandoned first, with one error line,
// and the new frame goes on after the frame slots and swapchain are rebuilt.
//
// VK_EndFrame: closes a pass left open (logged once per context), records the
// release barrier, resets the slot fence just before the submit, submits and
// presents. Ok = submitted (an OUT_OF_DATE or SUBOPTIMAL present only
// schedules a recreate); Skipped = the frame was abandoned (not submitted or
// not presented) and the next VK_BeginFrame rebuilds the frame slots, or the
// VkFrame was not the open frame's (refused, one error line, the open frame
// untouched); DeviceLost. Must be called once for every VK_BeginFrame that
// returned Ok. VK_Shutdown with a frame still open abandons it first (one
// warning).
//
// Re-entry. A VK_BeginFrame or VK_EndFrame that arrives while one of them is
// running (a window callback delivered during the present, say) is refused:
// Skipped, one error line, nothing touched (`out` included). A frame function
// re-entered between those calls is the program's to guard against (see the
// README example); the module contains it as far as it can: the inner
// VK_BeginFrame recovers the outer frame like a missed VK_EndFrame and gives
// that slot a fresh command buffer, so the module never resets, records into
// or submits the outer frame's buffer again, however many inner frames run
// (it is freed at VK_Shutdown); and every later frame or screen-pass call
// with the outer (stale) VkFrame is refused, VK_EndFrame with Skipped.
// At most 16 stale buffers are retired per context; past that (or if the
// allocation fails) the error is logged, the buffer stays in its slot, and only
// the recovering frame itself is kept off it (it runs on the other slot).
// A VkFrame that did not come from the matching VK_BeginFrame (built by
// hand, zeroed) is refused the same way; the next VK_BeginFrame then
// abandons and recovers the frame left open.
// -----------------------------------------------------------------------------
enum class VkFrameStatus { Ok, Skipped, DeviceLost };
// serial is opaque: it names the frame VK_BeginFrame opened, and the calls
// that take a VkFrame refuse one whose serial is not the open frame's.
struct VkFrame { VkCommandBuffer cmd; uint32_t imageIndex; uint32_t frameIndex; uint32_t serial; };

// Screen pass settings. clear=false keeps what an earlier screen pass of the
// same frame drew (LOAD); on the first open of a frame it means "contents
// undefined" (the program overwrites every pixel). Depth (and stencil, when
// screenDepthFormat has one) is cleared at the first open of every frame
// whatever `clear` says, and at later opens only with clear=true.
struct VkScreenPassInfo {
    bool     clear = true;
    float    clearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    float    clearDepth = 1.0f;
    uint32_t clearStencil = 0;
};

VkFrameStatus VK_BeginFrame(VkContext& ctx, VkFrame& out);

// The screen pass draws into the frame target (VK_FrameTargetView) with the
// core's depth image when screenDepthFormat is set, and through the core's
// MSAA colour image, resolved into the frame target, when screenSamples > 1.
// The full extent is set as viewport and scissor on every open.
//
// Begin opens it with `info` (error if already open). Ensure opens it lazily:
// the first open of a frame uses the screen pass defaults (below; black,
// depth 1 until set), later opens load; it is a no-op while open. Suspend
// closes it so offscreen passes can run (a no-op when not open); Resume opens
// it again with LOAD (as Ensure). End closes it.
//
// Every close is a real vkCmdEndRendering, so with MSAA the resolve runs at
// each Suspend and End (always correct, one extra resolve per suspend); the
// tile-memory saving of the lazy pass applies with screenSamples == 1 only.
//
// Each of these refuses (one error line, nothing recorded) a VkFrame that is
// not the open frame's, and any call made while VK_BeginFrame or VK_EndFrame
// is running.
void VK_BeginScreenPass(VkContext& ctx, const VkFrame& frame, const VkScreenPassInfo& info);
void VK_EnsureScreenPass(VkContext& ctx, const VkFrame& frame);
void VK_SuspendScreenPass(VkContext& ctx, const VkFrame& frame);
void VK_ResumeScreenPass(VkContext& ctx, const VkFrame& frame);
void VK_EndScreenPass(VkContext& ctx, const VkFrame& frame);

// The settings of the screen pass's lazy first open (VK_EnsureScreenPass /
// VK_ResumeScreenPass) and of the pass VK_EndFrame runs in a frame that
// opened none; that one always clears, whatever info.clear says.
// VK_BeginScreenPass takes its own info and ignores these. Kept for the life
// of the context (any time, inside a frame or not; read at the next open);
// VK_Init starts from VkScreenPassInfo's defaults.
void VK_SetScreenPassDefaults(VkContext& ctx, const VkScreenPassInfo& info);

VkFrameStatus VK_EndFrame(VkContext& ctx, const VkFrame& frame);

// Swapchain recreate. The request is honoured at the next VK_BeginFrame; call
// it from IWindowEvents::OnResize (required on Wayland, which reports no
// OUT_OF_DATE on resize; harmless elsewhere). VK_RecreateSwapchain does it
// now: it waits for the graphics queue (not the whole device), builds the new
// swapchain with oldSwapchain, then destroys the old one with its views and
// per-image semaphores, and resizes the screen depth and MSAA images. Not
// inside a frame, nor from a callback while VK_BeginFrame or VK_EndFrame runs
// (refused, logged). False with a zero drawable size (minimized; it stays
// pending) or on failure (logged).
void VK_RequestSwapchainRecreate(VkContext& ctx);
bool VK_RecreateSwapchain(VkContext& ctx);

// The frame target: the acquired swapchain image (or the float scene image
// while HDR output is active). VK_NULL_HANDLE for an index out of range.
// A frame in which no screen pass ran still gets one: VK_EndFrame opens and
// closes a clearing screen pass (the screen pass defaults' clear values) so
// the target has defined contents and reaches PRESENT_SRC through the normal
// path.
VkImageView VK_FrameTargetView(const VkContext& ctx, uint32_t imageIndex);
VkExtent2D  VK_FrameTargetExtent(const VkContext& ctx);

// The swapchain's own images, for readback and capture code (a screenshot).
// Both read what the core already tracks; neither adds state.
//
// VK_SwapchainImageCount: the number of images of the current swapchain; 0 on
// a headless context, on one that is not initialized, and while no swapchain
// exists (a window minimized at VK_Init). VK_SwapchainImage: the image of
// imageIndex (VkFrame::imageIndex inside a frame); VK_NULL_HANDLE for an index
// out of range (count included). A recreate replaces the images, so never
// keep one across frames.
//
// Layout: between VK_EndScreenPass and VK_EndFrame, the frame's image is in
// COLOR_ATTACHMENT_OPTIMAL when HDR output is not active (while it is, the
// screen pass drew into VK_HdrSceneImage and the swapchain image is written
// only by VK_EndFrame's encode). A caller that changes that layout (to
// TRANSFER_SRC_OPTIMAL for a copy, with VK_CmdImageBarrier) must put it back
// to COLOR_ATTACHMENT_OPTIMAL before VK_EndFrame, whose release barrier starts
// from that layout. A copy needs ctx.swapchainTransferSrc: without it the
// images have no TRANSFER_SRC usage.
uint32_t VK_SwapchainImageCount(const VkContext& ctx);
VkImage  VK_SwapchainImage(const VkContext& ctx, uint32_t imageIndex);

// Frame pacing: the question a frame loop asks. True when the program must run
// its own frame limiter: VK_PresentModeNeedsLimiter(ctx.presentMode) for a
// context with a swapchain; false when there is none (headless, not
// initialised, or the swapchain is not created yet because the window is
// minimized: there is nothing to pace). The answer can change at a swapchain
// recreate; ask again each frame (cheap).
bool VK_NeedsFrameLimiter(const VkContext& ctx);

inline VkFormat VK_ActiveColorFormat(const VkContext& ctx) { return ctx.activeColorFormat; }
inline VkFormat VK_SdrFormat(const VkContext& ctx) { return ctx.sdrFormat; }
// The key a pipeline for the pass open right now must be built for (dynamic
// rendering ties a pipeline to the attachment formats and sample count);
// { UNDEFINED, UNDEFINED, 0 } outside a pass.
inline VkPipelineKey VK_ActivePipelineKey(const VkContext& ctx)
{
    return VkPipelineKey{ ctx.activeColorFormat, ctx.activeDepthFormat, ctx.activeSamples };
}
// True for the depth formats with a stencil aspect. A pipeline drawing into a
// screen pass with such a depth format sets stencilAttachmentFormat to it too.
inline bool VK_FormatHasStencil(VkFormat f)
{
    return f == VK_FORMAT_D16_UNORM_S8_UINT || f == VK_FORMAT_D24_UNORM_S8_UINT ||
           f == VK_FORMAT_D32_SFLOAT_S8_UINT || f == VK_FORMAT_S8_UINT;
}

// Test support. Asks for a copy of this frame's presented image, recorded by
// VK_EndFrame after the screen pass closes and before the release barrier.
// When a readback was requested, VK_EndFrame waits (without a timeout) for
// this frame's fence after the present: a stall every such frame, and a hang
// on a hung GPU, which is why this is test support only. So `out` holds width * height RGBA8 pixels (top row first,
// converted from BGRA when the swapchain is BGRA) and w / h are set as soon as
// VK_EndFrame has returned Ok; VK_FlushDeferred afterwards is harmless. The
// three references must stay valid until then. Bytes are as stored: sRGB-
// encoded on an _SRGB swapchain.
//
// The copy is always of the SWAPCHAIN image, the picture that is presented:
// - SDR: the frame target itself (the swapchain image).
// - HDR test mode (hdrSdrSwapchain): the encode pass's output on the SDR
//   swapchain, i.e. the scene image's values as the SDR swapchain stores
//   them (scene 1.0 white reads 255), not the float scene image.
// - HDR10: refused (false, logged as a warning): the swapchain is 10-bit PQ,
//   not 8-bit.
// False (nothing recorded) when ctx.swapchainTransferSrc is false, the
// swapchain is not 8-bit RGBA/BGRA, the frame is not open, or the buffer
// cannot be made.
bool VK_ReadbackFrameRGBA8(VkContext& ctx, const VkFrame& frame, std::vector<uint8_t>& out, uint32_t& w, uint32_t& h);

// Test support: fault injection. Arms ONE fault on a live context; it fires
// at the next call of its site and is then disarmed (one-shot). The site
// makes the real call's result the injected failure, so what follows is the
// frame code's real failure path, not a test copy of it. Arming another
// fault replaces an armed one; None disarms. Ignored on a context that was
// never initialized; VK_Shutdown drops an armed fault. Compiled into every
// build (one branch per site); a program never calls it.
//
//   FailBeginCommandBuffer  VK_BeginFrame: vkBeginCommandBuffer, after a
//       successful acquire, reports VK_ERROR_OUT_OF_DEVICE_MEMORY. The frame
//       is abandoned: VK_BeginFrame returns Skipped and the next one rebuilds
//       the frame slots and the swapchain.
//   RejectSubmit  VK_EndFrame: vkQueueSubmit2 reports
//       VK_ERROR_OUT_OF_DEVICE_MEMORY instead of submitting (the fence is
//       already reset). Abandoned as above; VK_EndFrame returns Skipped.
//   PresentOutOfDate  VK_EndFrame: the real present runs, and its result is
//       then reported as VK_ERROR_OUT_OF_DATE_KHR. VK_EndFrame returns Ok; the
//       next VK_BeginFrame recreates the swapchain and the frame slots.
//   DeviceLostOnSubmit  VK_EndFrame: vkQueueSubmit2 reports
//       VK_ERROR_DEVICE_LOST instead of submitting. It goes through
//       VK_CheckResult like a real loss: ctx.deviceLost latches, VK_EndFrame
//       returns DeviceLost, and recovery is VK_Shutdown + VK_Init.
//
// The faults that must act before the context exists are not here: VK_Init
// reads the environment variable VK_CORE_TEST_FAIL. With the value
// "command_objects" it fails part-way through making the command objects
// (device alive), so the cleanup of a partial init can be tested. With
// "device_optional" the vkCreateDevice attempt that carries any of
// VkInitInfo's optional extensions or features reports failure without being
// made (an attempt without them is not touched), so the retry without them
// can be tested.
enum class VkDebugFault { None, FailBeginCommandBuffer, RejectSubmit, PresentOutOfDate, DeviceLostOnSubmit };
void VK_DebugInject(VkContext& ctx, VkDebugFault fault);

// -----------------------------------------------------------------------------
// HDR10 output (hdr_math.h holds the maths and the hdr::Mode / hdr::Tone
// values). While ctx.hdrActive the screen pass draws into a float scene image
// (kVkHdrSceneFormat, swapchain extent; with MSAA the MSAA colour image has
// that format too and resolves into it) and VK_EndFrame, after the screen
// pass closes, encodes it into the swapchain image: PQ / BT.2020 on a 10-bit
// HDR10 swapchain, values copied through in test mode. Programs build their
// pipelines from VK_ActivePipelineKey and never notice the difference.
// Scene values are linear light, BT.709 primaries, 1.0 = paper white.
// -----------------------------------------------------------------------------

// 0 off, 1 auto, 2 on, 3 test (anything else is off). Takes effect when the
// next swapchain is created: follow it with VK_RequestSwapchainRecreate (or
// VK_RecreateSwapchain between frames). VK_HdrNeedsSwapchainRecreate says
// when one is due. A live context only; VkInitInfo::hdrRequest seeds it.
void VK_SetHdrRequest(VkContext& ctx, int mode);

// Levels in nits; headroom is a multiplier (>= 1) of the peak in use.
// Clamped to hdr_math.h's limits. Read by the next frame's encode; a change
// also sends the HDR10 metadata again. VK_Init seeds them from VkInitInfo
// (hdrPaperWhite, hdrPeak, hdrHeadroom, hdrSdrTone) through the same clamp.
void VK_SetHdrLevels(VkContext& ctx, float paperWhite, float peak, float headroom);

// hdr::kToneSrgb or hdr::kToneGamma22 (anything else is gamma22). Read by the
// next frame's encode.
void VK_SetHdrSdrTone(VkContext& ctx, int tone);

// True when recreating the swapchain would change the HDR decision: the
// request differs from the one the swapchain was built with, or (auto mode
// with queryDisplay = true) the display under the window switched HDR on or
// off since then. Querying the display is not free: about once a second, not
// every frame. False without a swapchain.
bool VK_HdrNeedsSwapchainRecreate(VkContext& ctx, bool queryDisplay);

// The float scene image while HDR output is active (TRANSFER_SRC usage, for
// float screenshots), VK_NULL_HANDLE otherwise. Between the end of the
// screen pass and VK_EndFrame it is in COLOR_ATTACHMENT_OPTIMAL. A caller who
// changes its layout there (a copy from TRANSFER_SRC_OPTIMAL, say) must
// return it to COLOR_ATTACHMENT_OPTIMAL before VK_EndFrame, whose encode
// barrier starts from that layout. It is replaced at every swapchain recreate.
VkImage VK_HdrSceneImage(const VkContext& ctx);

// -----------------------------------------------------------------------------
// Memory and buffers (VMA, one allocator per context).
//
// GpuOnly:  device-local, never mapped (mapped stays null).
// CpuToGpu: host-visible and coherent, persistently mapped; write through
//           `mapped` with no flush. Staging, uniforms, dynamic vertices.
// GpuToCpu: host-visible and coherent, persistently mapped, cached where
//           the device offers it. Readback; read after the GPU work's fence.
// -----------------------------------------------------------------------------
enum class VkMemUse { GpuOnly, CpuToGpu, GpuToCpu };

struct VkBufferRes {
    VkBuffer      buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    void*         mapped = nullptr;
    VkDeviceSize  size = 0;
};

// A live buffer in out is destroyed (deferred) first. On failure (logged)
// out is left empty.
bool VK_CreateBuffer(VkContext& ctx, VkDeviceSize size, VkBufferUsageFlags usage, VkMemUse use, VkBufferRes& out);
// Deferred (see VK_DeferDestroy); resets the struct at once.
void VK_DestroyBuffer(VkContext& ctx, VkBufferRes& buf);
// For code that still allocates memory itself. UINT32_MAX if none fits.
uint32_t VK_FindMemoryType(const VkContext& ctx, uint32_t typeBits, VkMemoryPropertyFlags props);

// Allocations VMA holds right now (buffers and images made by this module).
// For leak checks in tests and debug builds; walks VMA's statistics, so do
// not call it every frame.
uint32_t VK_DebugLiveAllocationCount(const VkContext& ctx);

// -----------------------------------------------------------------------------
// Deferred destroy. Never waits for the device.
//
// - While an upload is recording (VK_BeginUpload or a batch is open) the
//   object waits until that upload's submit has completed, then is routed
//   as below.
// - Inside a frame (VK_BeginFrame .. VK_EndFrame) it goes on the current frame
//   slot's list and is destroyed after that slot's fence wait at its next
//   VK_BeginFrame.
// - Outside a frame it goes on a pending list, destroyed by VK_FlushDeferred,
//   by VK_Shutdown, or once VK_BeginFrame has waited on both frame slots.
// Null handles are ignored. A buffer or image takes its VmaAllocation (null
// for one whose memory the caller owns).
// -----------------------------------------------------------------------------
void VK_DeferDestroy(VkContext& ctx, VkBuffer buffer, VmaAllocation allocation);
void VK_DeferDestroy(VkContext& ctx, VkImage image, VmaAllocation allocation);
void VK_DeferDestroy(VkContext& ctx, VkImageView view);
void VK_DeferDestroy(VkContext& ctx, VkSampler sampler);
void VK_DeferDestroy(VkContext& ctx, VkPipeline pipeline);
void VK_DeferDestroy(VkContext& ctx, VkDescriptorPool pool);
// Waits for the graphics queue, then destroys every deferred object that no
// open command buffer can reference (all but an open upload's and the
// current frame slot's). For load screens and tests.
void VK_FlushDeferred(VkContext& ctx);

// -----------------------------------------------------------------------------
// Uploads. One command buffer per context, submitted and waited for at the
// end. VK_BeginUpload/VK_EndUpload is one upload; a batch collects many
// texture creations into one submit and nests (only the outermost end
// submits). A plain upload cannot start while another upload or a batch is
// open. Texture creation records into an open upload or batch, or makes its
// own when none is open. VK_EndUpload also makes transfer writes visible to
// host reads, so a GpuToCpu buffer is ready to read when it returns.
// -----------------------------------------------------------------------------
bool VK_BeginUpload(VkContext& ctx);
bool VK_EndUpload(VkContext& ctx);
bool VK_BeginUploadBatch(VkContext& ctx);
bool VK_EndUploadBatch(VkContext& ctx);
// The recording upload command buffer; VK_NULL_HANDLE when none is open.
VkCommandBuffer VK_UploadCmd(VkContext& ctx);

// Image layout transition with stage and access masks derived from the two
// layouts (UNDEFINED, TRANSFER_SRC/DST, SHADER_READ_ONLY, COLOR_ATTACHMENT,
// DEPTH(_STENCIL)_ATTACHMENT, PRESENT_SRC). PRESENT_SRC to COLOR_ATTACHMENT
// and COLOR_ATTACHMENT to PRESENT_SRC use the swapchain acquire and release
// masks. Any other layout falls back to ALL_COMMANDS. SHADER_READ_ONLY covers
// sampling in vertex and fragment shaders only (no compute, tessellation or
// geometry stages); use your own barrier for those.
// From UNDEFINED (to any layout, COLOR_ATTACHMENT included) the barrier still
// waits for the new layout's own stage and writes, so an image reused every
// frame (a depth buffer, an offscreen colour target) is not written again
// before the previous use's writes finish. The core's own first transition of
// an acquired swapchain image is not made through this function.
void VK_CmdImageBarrier(VkContext& ctx, VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect,
                        VkImageLayout oldLayout, VkImageLayout newLayout, uint32_t baseMip, uint32_t mipCount);

// -----------------------------------------------------------------------------
// Textures. Sampled 2D images, left in SHADER_READ_ONLY_OPTIMAL on every
// level, with a view over all levels and their own sampler.
//
// Mips: generated with a linear blit cascade when asked for AND the format
// has BLIT_SRC, BLIT_DST and SAMPLED_IMAGE_FILTER_LINEAR in optimal tiling;
// otherwise the texture has one level (not an error).
// pixels: tightly packed level 0, byteCount = width * height * texel size.
// Supported texel sizes cover the common 8/16/32-bit colour formats; an
// unknown format is refused (logged).
// -----------------------------------------------------------------------------
struct VkTexture {
    VkImage       image = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VkImageView   view = VK_NULL_HANDLE;
    VkSampler     sampler = VK_NULL_HANDLE;
    VkFormat      format = VK_FORMAT_UNDEFINED;
    uint32_t      width = 0, height = 0, mipLevels = 0;
};

struct VkTextureDesc {
    VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
    uint32_t width = 0, height = 0;
    bool     generateMips = false;
    VkFilter filter = VK_FILTER_LINEAR;        // also picks the mipmap mode
    VkSamplerAddressMode addressMode = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    float    maxAnisotropy = 1.0f;             // >1 enables it; clamped to ctx.maxAnisotropy
    VkImageUsageFlags extraUsage = 0;          // added to SAMPLED | TRANSFER_DST (| TRANSFER_SRC with mips)
};

// A live texture in out is destroyed (deferred) first. On failure out is empty.
bool VK_CreateTexture(VkContext& ctx, const VkTextureDesc& desc, const void* pixels, size_t byteCount, VkTexture& out);
// Replaces level 0 (same size and format) and regenerates the mip chain.
bool VK_UpdateTexture(VkContext& ctx, VkTexture& tex, const void* pixels, size_t byteCount);
// RGBA8 shorthands: clamp-to-edge, linear (or nearest) filter, no anisotropy.
bool VK_CreateTextureRGBA8_SRGB_FromPixels(VkContext& ctx, const void* rgba8Pixels, uint32_t width, uint32_t height,
                                           VkTexture& outTex, bool generateMips = true, bool nearestFilter = false);
bool VK_CreateTextureRGBA8_UNORM_FromPixels(VkContext& ctx, const void* rgba8Pixels, uint32_t width, uint32_t height,
                                            VkTexture& outTex, bool generateMips = true, bool nearestFilter = false);
// Deferred; resets the struct at once.
void VK_DestroyTexture(VkContext& ctx, VkTexture& tex);

// First of D32_SFLOAT, D32_SFLOAT_S8_UINT, D24_UNORM_S8_UINT usable as an
// optimal-tiling depth attachment (the stencil formats only with
// needStencil). UNDEFINED if none or the format query is unavailable.
VkFormat VK_FindDepthFormat(const VkContext& ctx, bool needStencil);

// -----------------------------------------------------------------------------
// Images without pixels: a program's own attachments (offscreen colour
// targets, depth/stencil buffers, multisampled images), device-local through
// VMA, optimal tiling, one array layer, created in layout UNDEFINED. The view
// is 2D and covers every mip level and the given aspect. Move the image out
// of UNDEFINED with VK_CmdImageBarrier.
//
// aspect: 0 derives it from the format: COLOR for a colour format, DEPTH for
// a depth-only one, DEPTH | STENCIL for a depth-stencil one (STENCIL for
// S8_UINT). That is the view an ATTACHMENT needs. A view that SAMPLES a
// depth-stencil image must have one aspect: pass DEPTH (or STENCIL) for
// that, or make a second view of the image yourself. An aspect the format
// does not have (COLOR on a depth format, DEPTH or STENCIL on a colour one,
// STENCIL on a depth-only one) is refused: false, one error line, nothing
// created.
//
// samples: clamped to the highest power of two not above the request that
// the device allows for this format, usage and (for attachment usages) the
// framebuffer limits; the value used is in out.samples, with one warning line
// when it differs. mipLevels: 0 counts as 1; clamped (one warning) to the full
// chain and the device limit; must be 1 with samples > 1 (refused otherwise).
// -----------------------------------------------------------------------------
struct VkImageRes {
    VkImage       image = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VkImageView   view = VK_NULL_HANDLE;
    VkFormat      format = VK_FORMAT_UNDEFINED;
    uint32_t      width = 0, height = 0, mipLevels = 0;
    uint32_t      samples = 0;
};

struct VkImageDesc {
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t width = 0, height = 0;
    uint32_t mipLevels = 1;
    uint32_t samples = 1;
    VkImageUsageFlags usage = 0;
    VkImageAspectFlags aspect = 0;   // 0 = from the format (see above)
};

// No pixels; layout UNDEFINED. A live image in out is destroyed (deferred)
// first. Handles are stored only on success; on failure (logged) out is empty.
bool VK_CreateImage(VkContext& ctx, const VkImageDesc& desc, VkImageRes& out);
// Deferred (see VK_DeferDestroy), view and image; resets the struct at once.
void VK_DestroyImage(VkContext& ctx, VkImageRes& img);

// -----------------------------------------------------------------------------
// Shaders. The words must form a SPIR-V module (magic, whole instructions,
// a capability, memory model and entry point); anything else is refused
// before the driver sees it. VK_NULL_HANDLE on failure (logged). The caller
// destroys the module with ctx.vkDestroyShaderModule_.
// -----------------------------------------------------------------------------
VkShaderModule VK_CreateShaderModule(VkContext& ctx, const uint32_t* words, size_t byteCount);
VkShaderModule VK_CreateShaderModuleFromFile(VkContext& ctx, const char* utf8Path);

// Pipeline cache: ctx.pipelineCache exists from VK_Init on, always. With
// VkInitInfo::pipelineCachePath it is loaded from that file when the file's
// header matches this device, and written back by VK_Shutdown (atomic
// replace). A missing file starts empty quietly; a bad one starts empty with
// one warning.

// Per-frame helpers (VkFrameArena, VkDescriptorRing). Last on purpose: they
// need VkContext above, and the header's own include of this file is then a
// no-op under #pragma once in either include order.
#include "vk_frame_alloc.h"
