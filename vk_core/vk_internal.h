// SPDX-License-Identifier: MIT
// vk_internal.h - module-private. Not for users: VkContextImpl, the log
// macros and the function-table loader. Only the module's .cpp files include
// it.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "vk_core.h"
#include "vk_hdr.h"

// -----------------------------------------------------------------------------
// Logging. VkCoreLog formats a line and hands it to the callback set with
// VK_SetLogCallback; without one it returns at once.
// -----------------------------------------------------------------------------
#if defined(__GNUC__) || defined(__clang__)
void VkCoreLog(int level, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
#else
void VkCoreLog(int level, const char* fmt, ...);
#endif

#define VKC_INFO(...)  VkCoreLog(0, __VA_ARGS__)
#define VKC_WARN(...)  VkCoreLog(1, __VA_ARGS__)
#define VKC_ERROR(...) VkCoreLog(2, __VA_ARGS__)

// -----------------------------------------------------------------------------
// Run-time loader (vulkan-1.dll / libvulkan.so.1). No import library.
// -----------------------------------------------------------------------------
void* VkLoaderOpen();
PFN_vkGetInstanceProcAddr VkLoaderGetInstanceProcAddr(void* module);
void  VkLoaderClose(void* module);

// -----------------------------------------------------------------------------
// Function table. Each entry names one VkContextFunctions member. Groups say
// when an entry is loaded at all: an entry whose group is not enabled stays
// null, so a headless context never holds a surface or swapchain pointer.
// -----------------------------------------------------------------------------
enum class VkFnLevel : uint8_t { Global, Instance, Device };

enum VkFnGroup : uint32_t {
    kVkFnCore        = 1u << 0,
    kVkFnSurface     = 1u << 1,   // VK_KHR_surface + VK_KHR_swapchain
    kVkFnDebugUtils  = 1u << 2,   // VK_EXT_debug_utils
    kVkFnHdrMetadata = 1u << 3,   // VK_EXT_hdr_metadata
};

// Loads every entry of `level` whose group is in `groups`. Returns false when
// a required one is missing, after one error line naming all of them.
bool VkLoadFunctions(VkContext& ctx, VkFnLevel level, uint32_t groups);

// VMA's allocator handle, declared as VMA declares it, so this header does
// not pull in vk_mem_alloc.h.
typedef struct VmaAllocator_T* VmaAllocator;

// -----------------------------------------------------------------------------
// Deferred destroy. One list type for every place objects wait: the open
// upload, each frame slot, and the pending list.
// -----------------------------------------------------------------------------
struct VkDeferredList {
    struct Buffer { VkBuffer buffer; VmaAllocation allocation; };
    struct Image  { VkImage image; VmaAllocation allocation; };
    std::vector<Buffer> buffers;
    std::vector<Image> images;
    std::vector<VkImageView> views;
    std::vector<VkSampler> samplers;
    std::vector<VkPipeline> pipelines;
    std::vector<VkDescriptorPool> descriptorPools;

    bool Empty() const;
    void Append(VkDeferredList& other);   // moves other's entries here
};

// -----------------------------------------------------------------------------
// VkContextImpl: everything users must not touch.
// -----------------------------------------------------------------------------
struct VkContextImpl {
    void* loaderModule = nullptr;                 // closed last in VK_Shutdown
    IPresentSurface* present = nullptr;           // null when headless; not owned
    VkDebugUtilsMessengerEXT debugMessenger = VK_NULL_HANDLE;
    uint32_t fnGroups = 0;                        // VkFnGroup bits that were loaded
    bool hdrMetadataEnabled = false;              // VK_EXT_hdr_metadata on the device
    std::vector<std::string> deviceExtensions;    // every device extension enabled (VK_DeviceExtensionEnabled)
    bool swapchainColorSpaceEnabled = false;      // VK_EXT_swapchain_colorspace on the instance

    // Test support. Set by VK_Init from the environment variable
    // VK_CORE_TEST_FAIL (value "command_objects"): init then fails part-way
    // through the command objects, after the device exists, so the cleanup of
    // a partial init can be tested. An environment variable because the
    // hook must be armed before VK_Init allocates this struct, and the module
    // may hold no file-scope state.
    bool testFailCommandObjects = false;
    // Test support, the same variable with the value "device_optional": the
    // vkCreateDevice attempt that carries any of the program's optional
    // extensions or features reports failure without being made, so the
    // retry without them can be tested.
    bool testFailDeviceOptional = false;
    // Test support: the fault VK_DebugInject armed, consumed by its site.
    VkDebugFault debugFault = VkDebugFault::None;
    // The last HDR decision line logged (level and text), so the decision is
    // logged only when it or its reason changes, not at every recreate.
    std::string hdrDecisionLogged;

    // VkInitInfo values kept for the code that acts on them later (swapchain,
    // pipeline cache); VkInitInfo itself is gone after VK_Init returns. The
    // HDR request lives in ctx.hdrRequest (it changes at run time).
    std::string pipelineCachePath;
    bool vsync = true;
    VkPresentPref presentPref = VkPresentPref::Strict;
    VkSdrSurfacePref sdrSurface = VkSdrSurfacePref::Srgb;
    VkFormat screenDepthFormat = VK_FORMAT_UNDEFINED;
    uint32_t screenSamples = 1;

    VmaAllocator allocator = nullptr;

    // Upload state. uploadRecording: ctx.uploadCmd is between begin and
    // end. uploadBatchDepth: open VK_BeginUploadBatch calls.
    bool uploadRecording = false;
    int  uploadBatchDepth = 0;
    // Set when an upload's completion could not be established (fence wait
    // and queue idle both failed without a device loss): its command buffer
    // may still be pending, so no upload may reset the pool again.
    bool uploadUnusable = false;
    // Test hook: queue submits made by VK_EndUpload. Tests read it to prove
    // a batch submits once.
    uint32_t testUploadSubmitCount = 0;
    // Test hook: the create info of the last sampler VK_CreateTexture made
    // (filters, anisotropy), which Vulkan offers no way to read back.
    VkSamplerCreateInfo testLastTextureSampler{};
    // Test hook: the aspect of the last view VK_CreateImage made (derived
    // from the format when the caller passed 0); Vulkan cannot read it back.
    VkImageAspectFlags testLastImageViewAspect = 0;

    // Deferred destroy. While an upload records, the module's own objects
    // (staging buffers, a texture that failed half-built) go to uploadOwned
    // and are destroyed once the upload's fence is waited; objects users
    // defer go to uploadDeferred and are then routed like any other, because
    // an in-flight frame may still use them.
    VkDeferredList uploadOwned;
    VkDeferredList uploadDeferred;
    VkDeferredList slotDeferred[VkContext::kFramesInFlight];
    VkDeferredList pending;
    // Bit per frame slot whose fence has been waited since the last push to
    // `pending`; when every bit is set, nothing in `pending` can be in use.
    uint32_t pendingSlotsWaited = 0;
    // Set by the frame code between VK_BeginFrame and VK_EndFrame; deferrals
    // then go to slotDeferred[ctx.frameIndex].
    bool inFrame = false;

    // ---- Swapchain (vk_swapchain.cpp). Private so no program keeps a
    // swapchain image or view across a recreate.
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    std::vector<VkImage> swapchainImages;
    std::vector<VkImageView> swapchainViews;
    // renderFinished is per swapchain IMAGE, not per frame slot: a slot can
    // come round again while the presentation engine still waits on the
    // semaphore its last image's present used.
    std::vector<VkSemaphore> renderFinished;
    // Honoured by the next VK_BeginFrame: VK_RequestSwapchainRecreate, a
    // SUBOPTIMAL acquire or present, an OUT_OF_DATE present, a resize seen
    // while minimized, or a swapchain deferred at VK_Init.
    bool recreatePending = false;
    // The frame slots' semaphores and fences must be rebuilt (inside the
    // next recreate): after an OUT_OF_DATE present, and after an abandoned
    // frame, which left an imageAvailable semaphore signalled with nothing
    // to wait on it and possibly a fence reset with no submit to signal it.
    bool rebuildSlotSync = false;
    // Slot of an abandoned frame whose acquire succeeded (its imageAvailable
    // semaphore has a signal nothing waited on); -1 when none.
    int abandonedAcquireSlot = -1;
    // Test hooks: swapchains created and frame-slot sync rebuilds since VK_Init.
    uint32_t testSwapchainCreates = 0;
    uint32_t testSlotSyncRebuilds = 0;

    // Screen pass attachments owned by the core, recreated with the swapchain.
    VkImage       screenDepthImage = VK_NULL_HANDLE;
    VmaAllocation screenDepthAllocation = nullptr;
    VkImageView   screenDepthView = VK_NULL_HANDLE;
    VkImage       screenMsaaImage = VK_NULL_HANDLE;
    VmaAllocation screenMsaaAllocation = nullptr;
    VkImageView   screenMsaaView = VK_NULL_HANDLE;
    // The float scene image (kVkHdrSceneFormat), only while ctx.hdrActive.
    // A swapchain part like the two above: made before the swapchain it
    // belongs to and destroyed with it.
    VkImage       hdrSceneImage = VK_NULL_HANDLE;
    VmaAllocation hdrSceneAllocation = nullptr;
    VkImageView   hdrSceneView = VK_NULL_HANDLE;

    // ---- HDR10 encode pass (vk_hdr.cpp). Per context: two contexts may
    // run HDR output side by side.
    HdrOutputVK hdr;

    // ---- Frame (vk_frame.cpp, vk_screen_pass.cpp)
    bool frameOpen = false;               // between an Ok VK_BeginFrame and its VK_EndFrame
    VkCommandBuffer frameCmd = VK_NULL_HANDLE;
    uint32_t frameImageIndex = 0;
    uint32_t frameSlot = 0;
    bool passOpen = false;                // a screen-pass rendering instance is open
    bool passOpenedThisFrame = false;     // later opens LOAD instead of clearing
    VkScreenPassInfo passInfo;            // VK_SetScreenPassDefaults: lazy first open, VK_EndFrame's own pass
    bool loggedPassLeftOpen = false;      // VK_EndFrame's "pass left open" note, once
    // Re-entry guard: true while VK_BeginFrame or VK_EndFrame runs. A frame
    // call (or a screen-pass call) that arrives meanwhile, from a callback the
    // module or the driver makes on this thread, is refused.
    bool inFrameCall = false;
    // VkFrame::serial of the open frame (0 when none is open) and the last
    // one handed out. 0 is never a frame's, so a zeroed VkFrame never matches.
    uint32_t frameSerial = 0;
    uint32_t lastFrameSerial = 0;
    // Command buffers of stale frames VK_BeginFrame recovered (a missed
    // VK_EndFrame, or the outer half of a re-entered frame function that may
    // still record into one). Each was replaced in ctx.cmdBuffers by a fresh
    // buffer from the same pool and is never reset, freed or submitted by the
    // module again: VK_Shutdown frees them with the pool. Capped, so a
    // program that re-enters every frame through a long drag cannot grow it
    // without bound; past the cap the stale buffer stays in its slot (the
    // fallback below).
    static constexpr size_t kMaxParkedCmdBuffers = 16;
    std::vector<VkCommandBuffer> parkedCmdBuffers;
    // Fallback only (cap reached or the allocation failed): the slot of the
    // stale frame, whose buffer stayed in place; -1 when none. The next frame
    // that opens avoids it, so that buffer is at least not reset by the
    // recovering frame itself.
    int staleFrameSlot = -1;

    // VK_ReadbackFrameRGBA8 request of the open frame.
    struct Readback {
        bool requested = false;
        VkBufferRes buffer;
        std::vector<uint8_t>* out = nullptr;
        uint32_t* w = nullptr;
        uint32_t* h = nullptr;
        uint32_t width = 0, height = 0;
        bool bgra = false;
    } readback;
};

// -----------------------------------------------------------------------------
// Module-private hooks between the .cpp files.
// -----------------------------------------------------------------------------

// vk_memory.cpp
bool VkInternal_CreateAllocator(VkContext& ctx);       // VK_Init, after the device
void VkInternal_DestroyAllocator(VkContext& ctx);      // VK_Shutdown, after the idle; logs leaks
void VkInternal_DestroyList(VkContext& ctx, VkDeferredList& list);
// A device-local image through VMA (keeps VMA's header in vk_memory.cpp).
bool VkInternal_CreateImage(VkContext& ctx, const VkImageCreateInfo& info, VkImage& outImage, VmaAllocation& outAllocation);
// The module's own objects recorded into the open upload (see uploadOwned).
void VkInternal_DeferOwned(VkContext& ctx, VkBuffer buffer, VmaAllocation allocation);
void VkInternal_DeferOwned(VkContext& ctx, VkImage image, VmaAllocation allocation);
void VkInternal_DeferOwned(VkContext& ctx, VkImageView view);
void VkInternal_DeferOwned(VkContext& ctx, VkSampler sampler);
// Called by VK_EndUpload once its fence wait succeeded: destroys uploadOwned
// and routes uploadDeferred to the current slot or pending.
void VkInternal_UploadCompleted(VkContext& ctx);
// For the frame code (VK_BeginFrame), right after the fence wait of `slot`:
// destroys that slot's list, and the pending list once every slot has been
// waited since the last pending push.
void VkInternal_DrainSlot(VkContext& ctx, uint32_t slot);
// VK_Shutdown, after the device idle: destroys every list.
void VkInternal_DestroyAllDeferred(VkContext& ctx);

// vk_upload.cpp
// The frame's first transition of an ACQUIRED swapchain image, UNDEFINED ->
// COLOR_ATTACHMENT_OPTIMAL (colour aspect, mip 0), with the swapchain acquire
// masks of LESSONS.md item 2: no source access, because the acquire semaphore
// orders the presentation engine's use. Only the frame target acquire and the
// HDR encode call it; VK_CmdImageBarrier gives UNDEFINED -> COLOR_ATTACHMENT
// the general masks, which wait for the image's earlier colour writes.
void VkInternal_CmdSwapchainAcquireBarrier(VkContext& ctx, VkCommandBuffer cmd, VkImage image);

// vk_pipeline.cpp
bool VkInternal_CreatePipelineCache(VkContext& ctx);   // VK_Init; false only if even an empty cache fails
void VkInternal_SaveAndDestroyPipelineCache(VkContext& ctx);  // VK_Shutdown, before the device goes

// vk_swapchain.cpp
// VK_Init, windowed only: chooses sdrFormat, clamps the screen sample count
// and depth format, and makes the first swapchain (deferred, not failed,
// when the window has no area).
bool VkInternal_InitSwapchain(VkContext& ctx);
// VK_Shutdown, after the device idle and before the allocator: the swapchain,
// its views and semaphores, and the screen depth and MSAA images.
void VkInternal_DestroySwapchain(VkContext& ctx);
// The recreate behind VK_BeginFrame and VK_RecreateSwapchain: queue idle,
// slot sync rebuild when flagged, new swapchain with oldSwapchain, screen
// images. False with a zero extent (recreatePending stays set) or on failure.
bool VkInternal_Recreate(VkContext& ctx);
// After an abandoned frame: one empty batch waits on the imageAvailable signal
// its acquire left, so the semaphore can be destroyed once the queue is idle.
// The recreate calls it (logFailure true), and VK_Shutdown before its idle
// (false). A no-op when no abandoned acquire is outstanding.
void VkInternal_ConsumeAbandonedAcquire(VkContext& ctx, bool logFailure);

// vk_hdr.cpp
// The HDR decision for one swapchain creation.
struct VkHdrDecision {
    bool want = false;              // build the scene image and encode pass
    bool sdrSwapchain = false;      // test mode: `format` is the SDR format
    VkSurfaceFormatKHR format{};    // the swapchain format to use when wanted
};
// Reads the display state into ctx.displayHdr*, sets ctx.hdrRequestApplied
// and ctx.hdrAvailable, and decides. One log line when the request is not
// off and the decision or its reason differs from the last one logged: info
// when available (or auto finds no HDR), a warning when "on" or "test" cannot
// be met. `fmts` is the surface's list, `sdr` the SDR format chosen for this
// swapchain. A later setup failure in the swapchain code clears
// ctx.hdrAvailable again.
VkHdrDecision VkInternal_HdrDecide(VkContext& ctx, const std::vector<VkSurfaceFormatKHR>& fmts,
                                   const VkSurfaceFormatKHR& sdr);
// The encode pass objects and the pipeline for `target`. False on failure.
bool VkInternal_HdrPrepare(VkContext& ctx, VkFormat target);
// Sends the HDR10 metadata for the current levels (records what it sent);
// nothing in test mode or without VK_EXT_hdr_metadata.
void VkInternal_HdrApplyMetadata(VkContext& ctx);
// VK_EndFrame, after the screen pass closed: scene to SHADER_READ_ONLY, the
// swapchain image to COLOR_ATTACHMENT, metadata when the levels moved, the
// encode draw. Leaves the swapchain image in COLOR_ATTACHMENT_OPTIMAL.
void VkInternal_HdrEncode(VkContext& ctx, VkCommandBuffer cmd, uint32_t imageIndex);
// VK_Shutdown, device idle.
void VkInternal_HdrShutdown(VkContext& ctx);

// vk_frame.cpp
// The frame target the screen pass draws into: the swapchain image of
// imageIndex, or the float scene image while ctx.hdrActive, so the pass code
// never names the swapchain directly.
struct VkFrameTarget {
    VkImage     image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFormat    format = VK_FORMAT_UNDEFINED;
};
VkFrameTarget VkInternal_FrameTarget(const VkContext& ctx, uint32_t imageIndex);
// Records the frame target's transition for the frame's first screen-pass
// open (contents discarded: that open clears or overwrites).
void VkInternal_FrameTargetAcquire(VkContext& ctx, VkCommandBuffer cmd, uint32_t imageIndex);
// VK_Shutdown, BEFORE its consume step and device idle: a frame still open
// (VK_EndFrame never called) is abandoned like any other after its acquire,
// so its imageAvailable signal is recorded for VkInternal_ConsumeAbandonedAcquire.
// One warning. Its readback buffer goes to the deferred lists.
void VkInternal_AbandonOpenFrame(VkContext& ctx);
// VK_Shutdown, after the device idle: drops what is left of the frame state
// (a readback buffer, a frame still marked open).
void VkInternal_ShutdownFrame(VkContext& ctx);

// vk_screen_pass.cpp
// Opens the screen pass (first open of the frame: barriers and clear; later
// opens: LOAD after a barrier on every attachment).
void VkInternal_OpenScreenPass(VkContext& ctx, const VkScreenPassInfo& info);
void VkInternal_CloseScreenPass(VkContext& ctx);
