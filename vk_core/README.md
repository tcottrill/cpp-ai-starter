# vk_core: Vulkan 1.3 device, swapchain and frame layer

`vk_core` is the Vulkan foundation a game or emulator renderer sits on. It creates the instance and the device, owns the swapchain and the frame loop (fences, semaphores, acquire, submit, present, recreate), and gives a program buffers, textures, uploads, deferred destruction, shader modules, a pipeline cache file, two per-frame helpers and HDR10 output. It draws nothing itself: sprites, text, meshes and effects stay in the program. MIT.

It was extracted from the Vulkan code of two programs, one of them AAE, and keeps the timing fixes both paid for. `LESSONS.md` explains each of those fixes. Read it before changing the frame code.

Use this module instead of writing new Vulkan device, swapchain or frame code in a program.

| File | |
|---|---|
| `vk_core.h` | The one header a program includes. Every public function is declared and described there |
| `vk_frame_alloc.h` | `VkFrameArena` and `VkDescriptorRing` (included by `vk_core.h`) |
| `vk_present_policy.h` | `VkPresentPref`, `VK_ChoosePresentMode` and `VK_PresentModeNeedsLimiter`, the present-mode and frame-limiter rules (no GPU needed) |
| `vk_format_pipelines.h` | `VkPipelineKey` and `VkFormatPipelines`, a small table of pipelines per attachment set |
| `hdr_math.h` | HDR10 maths and setting helpers in plain C++, the CPU mirror of the encode shader |
| `vk_vulkan.h` | Defines `VK_NO_PROTOTYPES` and includes the vendored Vulkan header |
| `vk_internal.h`, `vk_hdr.h` | Module-private. Programs never include them |
| `vk_loader.cpp`, `vk_device.cpp`, `vk_swapchain.cpp`, `vk_frame.cpp`, `vk_screen_pass.cpp`, `vk_memory.cpp`, `vk_upload.cpp`, `vk_texture.cpp`, `vk_pipeline.cpp`, `vk_frame_alloc.cpp`, `vk_hdr.cpp` | The 11 source files to compile |
| `shaders/` | The HDR encode shaders (GLSL) and their compiled `.spv.inc` arrays, which are what the build uses |
| `utf8conv.h` | A byte-identical copy of this repository's `utf8conv` module (UTF-8 paths on Windows) |
| `third_party/vk_mem_alloc.h`, `third_party/VMA_LICENSE.txt` | Vulkan Memory Allocator (VMA) 3.5.0, MIT |
| `third_party/vulkan/`, `third_party/vk_video/` | Khronos Vulkan-Headers, `VK_HEADER_VERSION` 309 |
| `tools/compile_shaders.py` | Regenerates the `.spv.inc` files from GLSL (needs `glslc`) |
| `CMakeLists.txt` | Static library `shared_vk_core`; with `-DVK_CORE_BUILD_TESTS=ON`, the Linux test build |
| `tests/` | CPU tests, headless GPU tests (two files, one program), the windowed smoke test, `readme_example.cpp` (the "Frame loop" example below, compiled only), the two test scripts |
| `LESSONS.md` | Why each piece of the frame code is the way it is |

## Requirements

- A Vulkan 1.3 device with `synchronization2` and `dynamicRendering`. Both are core in 1.3; `VK_Init` switches them on. A device below 1.3 is skipped, and with none left `VK_Init` fails and logs `no Vulkan 1.3 device`.
- No Vulkan SDK to build. The headers are in `third_party/`. The Vulkan loader (`vulkan-1.dll` on Windows, `libvulkan.so.1` on Linux) is opened at run time, so there is no import library and no `-lvulkan`.
- `VK_NO_PROTOTYPES` is defined before the Vulkan header is read, so a global call such as `vkCmdDraw(...)` does not compile. Every Vulkan function is a member of the context, loaded at `VK_Init`: write `ctx.vkCmdDraw_(...)`. Each context loads its own pointers, so two contexts never share one. A device function the table does not hold (an optional extension's, say) is fetched with `ctx.vkGetDeviceProcAddr_(ctx.device, "vkXxx")` and kept per context.
- C++17 (MSVC or g++; C++20 is tested too). The module includes one header from outside its folder: `sys_window.h` from the `window` module, for `IPresentSurface` and `DisplayHdrInfo`.
- A window from the `window` module for a windowed context. `VkInitInfo::surface` takes its `IPresentSurface` (`GetSystemWindow().Presentation()`). With `surface = nullptr` the context is headless: device, memory, uploads and textures work, the frame API returns `Skipped`.

## Entry points

All declared in `vk_core.h` (and `vk_frame_alloc.h`), where each one has a comment that says exactly what it does.

Lifetime and errors

| Call | What it does |
|---|---|
| `VK_SetLogCallback(cb)` | `void cb(int level, const char* message)`; levels 0 info, 1 warning, 2 error. Process-wide. Without a callback the module is silent |
| `bool VK_Init(VkContext&, const VkInitInfo&)` | Instance, device, allocator, command objects, pipeline cache, and (windowed) the first swapchain. On failure the context is left fully reset |
| `void VK_Shutdown(VkContext&)` | Waits for the device, destroys everything, saves the pipeline cache. The same struct can be initialized again. Harmless on a reset context |
| `bool VK_CheckResult(VkContext&, VkResult, const char* operation)` | Logs a failed result and latches `ctx.deviceLost` on `VK_ERROR_DEVICE_LOST` |
| `bool VK_DeviceExtensionEnabled(const VkContext&, const char* name)` | True when that device extension was enabled at `VK_Init` (one of `optionalDeviceExtensions` the device listed, or one the module enables itself) |

`VkInitInfo` fields: `surface`, `appName`, `validation`, `vsync`, `presentPref`, `sdrSurface` (`Srgb` or `Unorm`), `screenDepthFormat`, `screenSamples`, `pipelineCachePath`, `hdrRequest`, `hdrPaperWhite`, `hdrPeak`, `hdrHeadroom`, `hdrSdrTone`, `optionalFeatures`, `optionalDeviceExtensions`, `optionalDeviceExtensionCount`.

Device features and extensions a renderer needs: set them in `VkInitInfo::optionalFeatures` (a `VkPhysicalDeviceFeatures`; each member set to `VK_TRUE` is enabled when the device has it, silently left off when it does not) and `optionalDeviceExtensions` / `optionalDeviceExtensionCount` (each name is enabled when the device lists it; one info line for one it does not). List an extension's dependencies too: the module enables exactly the names given and resolves no dependency, and an extension without one it needs makes the device creation invalid. `VK_Init` never fails over them: if `vkCreateDevice` fails while any of the program's optional extensions or features is on, it logs one warning and tries once more with none of them (the module's own extensions and features stay). They are dropped together, never one by one, because the result does not say which one was at fault. Read the result, not the request: `ctx.features` holds every 1.0 feature actually enabled (the module's own `samplerAnisotropy`, `fillModeNonSolid`, `depthClamp` and `wideLines` where present, plus the granted optional ones), and `VK_DeviceExtensionEnabled` says which extensions are on. The module loads no function of an optional extension: fetch it with `ctx.vkGetDeviceProcAddr_(ctx.device, "vkXxx")`, which works for any other device-level function too. An extension that needs its own feature structure in the device create chain cannot be switched on this way.

Frame

| Call | What it does |
|---|---|
| `VkFrameStatus VK_BeginFrame(VkContext&, VkFrame& out)` | Recreates the swapchain if one is due, waits for this frame slot's fence, frees what was deferred on the slot, acquires an image, resets and begins this slot's command buffer. Opens no pass. Returns `Ok`, `Skipped` or `DeviceLost`. `VkFrame::serial` (opaque) names the frame; every call that takes a `VkFrame` refuses one that is not the open frame's. Record through `VkFrame::cmd`: `ctx.cmdBuffers[slot]` is replaced when a stale frame is recovered |
| `VK_BeginScreenPass(ctx, frame, const VkScreenPassInfo&)` | Opens the screen pass with the given clear settings |
| `VK_EnsureScreenPass(ctx, frame)` | Opens it lazily: the first open of a frame uses the screen pass defaults (black, depth 1 until set), later opens load. A no-op while open |
| `VK_SuspendScreenPass(ctx, frame)` / `VK_ResumeScreenPass(ctx, frame)` | Close it for an offscreen pass; open it again with LOAD |
| `VK_EndScreenPass(ctx, frame)` | Closes it |
| `VK_SetScreenPassDefaults(ctx, const VkScreenPassInfo&)` | The clear settings of the lazy first open and of the pass `VK_EndFrame` runs in a frame that opened none (that one always clears). Kept for the life of the context; `VK_BeginScreenPass` takes its own |
| `VkFrameStatus VK_EndFrame(VkContext&, const VkFrame&)` | Closes a pass left open, runs the HDR encode if active, records the release barrier, submits and presents. Must be called once for every `Ok` from `VK_BeginFrame` |
| `VK_RequestSwapchainRecreate(ctx)` | Asks for a recreate at the next `VK_BeginFrame`. Call it from `IWindowEvents::OnResize` |
| `bool VK_RecreateSwapchain(VkContext&)` | Recreates now (between frames only) |
| `VK_FrameTargetView(ctx, imageIndex)`, `VK_FrameTargetExtent(ctx)` | The image the screen pass draws into (the swapchain image, or the float scene image while HDR is active) |
| `uint32_t VK_SwapchainImageCount(const VkContext&)`, `VkImage VK_SwapchainImage(const VkContext&, uint32_t imageIndex)` | The swapchain's images, for readback and capture code. 0 and `VK_NULL_HANDLE` on a headless context or with no swapchain; `VK_NULL_HANDLE` for an index out of range. Between `VK_EndScreenPass` and `VK_EndFrame` the frame's image is in `COLOR_ATTACHMENT_OPTIMAL` when HDR is not active; a caller that changes the layout (to copy from it) puts it back before `VK_EndFrame`. A copy needs `ctx.swapchainTransferSrc` |
| `bool VK_NeedsFrameLimiter(const VkContext&)` | True when the program must run its own frame limiter: `VK_PresentModeNeedsLimiter(ctx.presentMode)` while a swapchain exists, false without one (headless, not initialized, window minimized before the first swapchain). Ask each frame; a recreate can change the answer (see "Present modes and frame pacing") |
| `VK_ActivePipelineKey(ctx)`, `VK_ActiveColorFormat(ctx)`, `VK_SdrFormat(ctx)` | The formats and sample count of the pass open now; the 8-bit format chosen at init |
| `VK_FormatHasStencil(format)` | True for depth formats with a stencil aspect |
| `VK_CmdImageBarrier(ctx, cmd, image, aspect, oldLayout, newLayout, baseMip, mipCount)` | A layout transition with stage and access masks derived from the two layouts. From `UNDEFINED` it still waits for the new layout's own earlier writes, so an image reused every frame is safe |

Resources

| Call | What it does |
|---|---|
| `VK_CreateBuffer(ctx, size, usage, VkMemUse, VkBufferRes&)` / `VK_DestroyBuffer` | A buffer through VMA. `GpuOnly`, `CpuToGpu` (mapped, coherent) or `GpuToCpu` (mapped, coherent, cached where offered) |
| `VK_FindMemoryType(ctx, typeBits, props)` | For code that still allocates memory itself |
| `VK_DeferDestroy(ctx, ...)` | Overloads for a buffer, image (each with its `VmaAllocation`), image view, sampler, pipeline and descriptor pool. Never waits |
| `VK_FlushDeferred(ctx)` | Waits for the graphics queue, then destroys every deferred object no open command buffer can use. For load screens and tests |
| `VK_BeginUpload` / `VK_EndUpload`, `VK_BeginUploadBatch` / `VK_EndUploadBatch`, `VK_UploadCmd` | The upload command buffer. A batch collects many texture creations into one submit and nests |
| `VK_CreateTexture(ctx, const VkTextureDesc&, pixels, byteCount, VkTexture&)` | A sampled 2D texture with optional mip chain, filter, address mode and anisotropy |
| `VK_UpdateTexture(ctx, VkTexture&, pixels, byteCount)` | Replaces level 0 and regenerates the mips |
| `VK_CreateTextureRGBA8_SRGB_FromPixels`, `VK_CreateTextureRGBA8_UNORM_FromPixels` | RGBA8 shorthands |
| `VK_DestroyTexture(ctx, VkTexture&)` | Deferred; never stalls the device |
| `VK_CreateImage(ctx, const VkImageDesc&, VkImageRes&)` / `VK_DestroyImage(ctx, VkImageRes&)` | An image without pixels through VMA, for a program's own attachments: colour, depth/stencil or multisampled. Layout `UNDEFINED`; a view over every mip and the given aspect. `aspect = 0` takes it from the format: `COLOR` for a colour format, `DEPTH` for a depth-only one, `DEPTH \| STENCIL` for a depth-stencil one. That is the attachment view; a view that samples a depth-stencil image needs one aspect, so pass `DEPTH` (or `STENCIL`) for that. An aspect the format does not have (`COLOR` on a depth format, `DEPTH` or `STENCIL` on a colour one, `STENCIL` on a depth-only one) is refused: false, one error line, nothing created. The sample count is clamped to what the format allows for that usage (the value used is in `out.samples`, one warning when it differs). Destroy is deferred |
| `VK_FindDepthFormat(ctx, needStencil)` | First of D32_SFLOAT, D32_SFLOAT_S8_UINT, D24_UNORM_S8_UINT usable as a depth attachment |
| `VK_CreateShaderModule(ctx, words, byteCount)`, `VK_CreateShaderModuleFromFile(ctx, utf8Path)` | Checks the SPIR-V structure before the driver sees it. The caller destroys the module |

HDR10 output

| Call | What it does |
|---|---|
| `VK_SetHdrRequest(ctx, mode)` | 0 off, 1 auto, 2 on, 3 test. Takes effect at the next swapchain creation |
| `VK_SetHdrLevels(ctx, paperWhite, peak, headroom)`, `VK_SetHdrSdrTone(ctx, tone)` | The encode levels, read by the next frame |
| `VK_HdrNeedsSwapchainRecreate(ctx, queryDisplay)` | True when a recreate would change the HDR decision |
| `VK_HdrSceneImage(ctx)` | The float scene image while HDR is active, for float screenshots |

Per-frame helpers (`vk_frame_alloc.h`)

| Type | What it does |
|---|---|
| `VkFrameArena` | `Init`, `BeginFrame(ctx, frameIndex)`, `Alloc(ctx, size, align)` returning buffer, offset and mapped pointer, `Capacity`, `Offset`, `Shutdown`. One mapped buffer per frame slot; grows by replacing the buffer and deferring the old one |
| `VkDescriptorRing` | `Init(ctx, sizes, sizeCount, setsPerPool)`, `BeginFrame(ctx, frameIndex)`, `Alloc(ctx, layout)`, `PoolCount`, `Shutdown`. Per frame slot, a chain of descriptor pools that is reset, never destroyed, at `BeginFrame` |
| `VkArenaAlignUp`, `VkArenaFits`, `VkArenaGrownCapacity` | The arena's arithmetic as pure functions |

Present policy and pipelines (no GPU needed)

| Name | What it does |
|---|---|
| `VK_ChoosePresentMode(vsync, pref, modes, count)` | The present-mode rule (see "Present modes and frame pacing") |
| `VK_PresentModeNeedsLimiter(mode)` | The frame-limiter rule: false for FIFO and FIFO_RELAXED, true for every other mode |
| `VkPipelineKey`, `VkFormatPipelines` | Up to 8 pipelines kept per `{color, depth, samples}` key; the owner creates and destroys them |

Test support (compiled into every build; see "Test support in the library")

`VK_ReadbackFrameRGBA8`, `VK_DebugInject` with `VkDebugFault`, `VK_DebugLiveAllocationCount`, and the environment variables `VK_CORE_TEST_FAIL` and `VK_CORE_DEVICE`.

## Frame loop

This is a complete program body. Its frame makes the same calls in the same order as the `clear` scenario of `tests/smoke_main.cpp`: a window, `VK_Init` with the window's surface, then frames that open a screen pass with a clear colour, close it and end the frame. The same frame function runs from `OnModalFrame`, guarded against re-entry, as `window/README.md` requires, so the picture keeps moving while the window is dragged on Windows. The Windows and Linux entry files that call `AppMain` are described in `window/README.md`.

This example is `tests/readme_example.cpp`, compiled (not linked or run) by both test scripts as the `readme_example` line, with warnings as errors. Keep the two identical.

```cpp
#include <chrono>
#include <cstdio>
#include <thread>

#include "sys_window.h"
#include "vk_core.h"

static void Log(int level, const char* text) { std::fprintf(stderr, "[%d] %s\n", level, text); }

struct App : IWindowEvents {
    VkContext ctx;
    bool ready = false;     // VK_Init succeeded
    bool lost = false;      // the device was lost
    bool inFrame = false;   // guards RunFrame against re-entry

    // Required on Wayland, which reports no OUT_OF_DATE on a resize.
    void OnResize(int, int) override { if (ready) VK_RequestSwapchainRecreate(ctx); }
    // Windows runs a modal loop while the window is dragged or resized; draw
    // from it too, or the picture freezes until the mouse is released.
    void OnModalFrame() override { RunFrame(); }

    // One frame. Skipped: nothing drawn (minimized, swapchain just rebuilt).
    VkFrameStatus RunFrame()
    {
        if (!ready || lost || inFrame)
            return VkFrameStatus::Skipped;
        inFrame = true;
        VkFrame f;
        VkFrameStatus s = VK_BeginFrame(ctx, f);
        if (s == VkFrameStatus::Ok) {
            VkScreenPassInfo pass;
            pass.clearColor[0] = 0.25f;
            pass.clearColor[1] = 0.5f;
            pass.clearColor[2] = 0.75f;
            VK_BeginScreenPass(ctx, f, pass);
            // Draw into f.cmd here, with pipelines built for VK_ActivePipelineKey(ctx).
            VK_EndScreenPass(ctx, f);
            s = VK_EndFrame(ctx, f);
        }
        if (s == VkFrameStatus::DeviceLost)
            lost = true;    // or recover: see "Device loss"
        inFrame = false;
        return s;
    }
};

int AppMain(int, char**)
{
    VK_SetLogCallback(Log);
    Window_SetLogCallback(Log);
    ISystemWindow& window = GetSystemWindow();
    App app;
    WindowConfig cfg;
    cfg.title = "vk_core example";
    if (!window.Create(cfg, &app))
        return 1;

    VkInitInfo info;
    info.surface = window.Presentation();
    info.appName = "vk_core example";
    if (!VK_Init(app.ctx, info)) {
        window.Destroy();
        return 1;
    }
    app.ready = true;

    while (window.PumpEvents() && !app.lost) {
        if (app.RunFrame() == VkFrameStatus::Skipped)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));   // minimized: do not spin
    }

    app.ready = false;
    VK_Shutdown(app.ctx);
    window.Destroy();
    return window.ExitCode();
}
```

The loop has no frame limiter because the defaults (`Strict`, `vsync = true`) give FIFO, which paces it. A program that can end up with MAILBOX or IMMEDIATE must add one and run it while `VK_NeedsFrameLimiter(ctx)` is true: see the next section.

## Present modes and frame pacing

`VkInitInfo::presentPref` and `vsync` choose the present mode. `VK_ChoosePresentMode` in `vk_present_policy.h` is the whole rule.

| `presentPref` | `vsync = true` | `vsync = false` |
|---|---|---|
| `Strict` (default) | FIFO | IMMEDIATE, else MAILBOX, else FIFO |
| `LowLatency` | MAILBOX if offered, else FIFO | MAILBOX if offered, else IMMEDIATE, else FIFO |

Whether the program needs its own frame limiter depends on the mode actually chosen, `ctx.presentMode`, not on the preference, and the mode can change at any swapchain recreate (the surface's list of modes can change). Ask `VK_NeedsFrameLimiter(ctx)` each frame and run the limiter only while it is true; it is `VK_PresentModeNeedsLimiter(ctx.presentMode)` while a swapchain exists and false while none does (nothing is presented, so there is nothing to pace; a program whose `VK_BeginFrame` returns `Skipped` sleeps briefly instead, as the example above does). The rule behind it:

- FIFO: the display paces the loop (`VK_BeginFrame` waits). Run no frame limiter on top of it. Two pacers on slightly different clocks collide; measured in one source program, with vsync on and its own limiter running, this gave acquire stalls of up to 46 ms, a long frame followed by a 2 ms one, and audio running dry.
- FIFO_RELAXED: paced like FIFO (it tears only on a late frame). No frame limiter.
- MAILBOX or IMMEDIATE: nothing blocks. MAILBOX replaces the queued image; IMMEDIATE presents at once and may tear. Run a frame limiter, or the program renders thousands of frames a second and burns a CPU core and the GPU. Any other mode (the shared-refresh ones) counts as needing a limiter too.

So `LowLatency` with vsync on gives MAILBOX where the surface offers it (limiter needed) and FIFO where it does not (no limiter), and `Strict` with vsync off usually gives IMMEDIATE (limiter needed).

## Screen pass, depth and MSAA

The screen pass draws into the frame target. With `VkInitInfo::screenDepthFormat` set (use `VK_FindDepthFormat`), the core owns a depth image of the swapchain size. With `screenSamples` above 1 (clamped to what the device supports, logged once), the core owns an MSAA colour image and resolves it into the frame target. Both are recreated with the swapchain. The full extent is set as viewport and scissor on every open.

- Depth (and stencil, when the format has one) is cleared at the first open of every frame, whatever `VkScreenPassInfo::clear` says, and at later opens only with `clear = true`.
- `clear = false` on the first open means the contents are undefined: the program must overwrite every pixel.
- A frame in which no screen pass ran still gets one: `VK_EndFrame` opens and closes a clearing pass so the image has defined contents. It clears with the colour, depth and stencil of `VK_SetScreenPassDefaults` (black, depth 1 until set), and always clears, whatever their `clear` says.
- `VK_SetScreenPassDefaults` also sets what `VK_EnsureScreenPass` (and so `VK_ResumeScreenPass` when the pass has not been opened yet this frame) does at its first open. `VK_BeginScreenPass` ignores the defaults.
- A program's own attachments (an offscreen colour target, a shadow map, a multisampled image) come from `VK_CreateImage`. They start in `UNDEFINED`; move them with `VK_CmdImageBarrier`. A target cleared every frame can go from `UNDEFINED` each frame: the barrier still waits for the previous frame's writes to it.
- Dynamic rendering ties a pipeline to the attachment formats and sample count. Build pipelines for `VK_ActivePipelineKey(ctx)`, never for the swapchain format; `VkFormatPipelines` keeps one per key. A pipeline that draws into a depth format with stencil sets `stencilAttachmentFormat` too (`VK_FormatHasStencil`).
- A program's own offscreen pass sets `ctx.activeColorFormat`, `activeDepthFormat` and `activeSamples` while it is open and resets them when it closes, so its pipelines are chosen the same way. The screen pass refuses to open (logged) while those say another pass is open.

The lazy pass exists for tile GPUs, where every pass boundary writes all tiles out and reads them back. `VK_EnsureScreenPass` opens nothing until something draws, so offscreen work recorded first costs no suspend.

MSAA costs one extra resolve per suspend. Every suspend is a real `vkCmdEndRendering`, and under dynamic rendering the resolve runs at every end. This is always correct, but each `VK_SuspendScreenPass` resolves the whole image once more. The tile-memory saving of the lazy pass applies with `screenSamples == 1` only. Depth is never resolved.

## Per-frame helpers

`VkFrameArena` hands out ranges of a mapped buffer for vertices, indices and uniform data written each frame. `VkDescriptorRing` hands out descriptor sets that live for one frame. Each keeps one slot per frame in flight (`VkContext::kFramesInFlight`, 2).

The core does not track them. The owner calls `BeginFrame(ctx, f.frameIndex)` on each right after `VK_BeginFrame` returned `Ok`, and `Shutdown(ctx)` before `VK_Shutdown`. `VK_BeginFrame`'s fence wait is what proves the slot is free, so nothing in them waits.

- Arena ranges from earlier in the frame stay valid when the arena grows: each `VkArenaAlloc` carries its own `buffer`, and the old buffer is destroyed through `VK_DeferDestroy`.
- `align` is relative to the start of the buffer. For dynamic uniform offsets pass the device's `minUniformBufferOffsetAlignment`.
- The ring resets its pools at `BeginFrame` and adds a pool when one is full; it never destroys a pool inside a frame. Pools are created without `FREE_DESCRIPTOR_SET`.

## Buffers, textures, uploads and deferred destroy

- One VMA allocator per context. Host-visible memory is always coherent: write or read `mapped` with no flush.
- `VK_DestroyBuffer`, `VK_DestroyTexture` and `VK_DeferDestroy` never wait for the device. Where the object goes:
  - while an upload or batch is recording: it waits for that upload's submit, then is routed as below;
  - inside a frame (`VK_BeginFrame` to `VK_EndFrame`): the current frame slot's list, destroyed after that slot's fence wait at its next `VK_BeginFrame`;
  - outside a frame: a pending list, destroyed by `VK_FlushDeferred`, by `VK_Shutdown`, or once `VK_BeginFrame` has waited on both frame slots.
- Creating into a `VkBufferRes` or `VkTexture` that still holds a live object destroys the old one (deferred) first.
- An upload is submitted and waited for at `VK_EndUpload` (or the outermost `VK_EndUploadBatch`). A texture created with no upload open makes its own. Staging buffers and half-built textures are kept until their upload has run.
- Uploads may be made inside a frame (between `VK_BeginFrame` and `VK_EndFrame`), with or without a batch. They go to the queue before the frame's own command buffer, which is submitted at `VK_EndFrame`, so a texture created in the middle of a frame can be drawn in that same frame (the `upload_mid_frame` smoke scenario).
- Textures are left in `SHADER_READ_ONLY_OPTIMAL`. Mips are generated by a linear blit cascade when asked for and the format supports it; otherwise the texture has one level, which is not an error. A format that cannot be filtered linearly gets a NEAREST sampler (logged).
- Leaks: when VMA allocations are still live at `VK_Shutdown` (a buffer or texture the program never destroyed), it logs one error line with their count. `VK_DebugLiveAllocationCount` gives the same count at any time.

## HDR output

HDR10 output is part of the core because the swapchain format depends on it.

| `hdrRequest` | Meaning |
|---|---|
| 0 off | SDR only |
| 1 auto | HDR10 when the surface lists an HDR10 format and the display under the window does not report HDR off |
| 2 on | HDR10 whenever the surface lists an HDR10 format |
| 3 test | The whole HDR frame path (float scene image, encode pass) on the ordinary SDR swapchain, with values copied through. Needs no HDR display; the picture is the SDR picture |

- While HDR is active (`ctx.hdrActive`), the screen pass draws into a float scene image (`kVkHdrSceneFormat`, RGBA16F; with MSAA the MSAA image has that format too and resolves into it). `VK_EndFrame` then encodes it into the swapchain image: PQ and BT.2020 on a 10-bit HDR10 swapchain. Scene values are linear light, BT.709 primaries, 1.0 = paper white. Programs that build pipelines from `VK_ActivePipelineKey` do not notice the difference.
- `ctx.sdrFormat`, the 8-bit format chosen at `VK_Init`, never changes, so offscreen targets and pipelines built for it stay valid when HDR switches on or off.
- The decision is made at every swapchain creation. Any setup failure falls back to SDR with one warning line. `VK_SetHdrRequest` takes effect only at the next creation: follow it with `VK_RequestSwapchainRecreate`. In auto mode, call `VK_HdrNeedsSwapchainRecreate(ctx, true)` about once a second (not every frame; the display query is not free) to follow the user switching HDR on the desktop.
- Levels: seed them in `VkInitInfo` (`hdrPaperWhite` 200 nits, `hdrPeak` 1000 nits, `hdrHeadroom` 1, `hdrSdrTone` gamma 2.2 by default) or set them after init with `VK_SetHdrLevels` and `VK_SetHdrSdrTone`. Values set on a context before `VK_Init` are not kept: `VK_Init` resets the whole struct. Both paths clamp to the limits in `hdr_math.h`. The HDR10 metadata is sent again only when the levels move.
- With MSAA, HDR is refused (SDR) when RGBA16F does not allow the screen sample count: one info line in auto mode, one warning in "on" and test mode. The sample count is fixed at `VK_Init` for the life of the context.
- `VK_ReadbackFrameRGBA8` always copies the swapchain image: in SDR the frame itself; in test mode the encode's output on the SDR swapchain (scene 1.0 white reads 255); on an HDR10 swapchain it refuses (false, one warning), because the image is 10-bit PQ.
- `VK_HdrSceneImage` is in `COLOR_ATTACHMENT_OPTIMAL` between the end of the screen pass and `VK_EndFrame`. A caller that copies from it must put it back in that layout before `VK_EndFrame`.

## Device loss

`VK_CheckResult` latches `ctx.deviceLost` when any call the module makes returns `VK_ERROR_DEVICE_LOST`. From then on:

- `VK_BeginFrame` returns `DeviceLost` at once, without waiting. `VK_EndFrame` on an open frame returns `DeviceLost` and submits nothing.
- The screen-pass calls record nothing. Uploads and texture creation refuse (logged).
- The latch stays until `VK_Shutdown`. The module does not rebuild anything itself.

Recovery is the program's, in this order:

1. Destroy your own Vulkan objects (pipelines, layouts, textures, buffers, arenas, rings) as you would at exit. Destroying objects on a lost device is allowed.
2. `VK_Shutdown(ctx)`. If the last frame was abandoned after its acquire (as a device loss at submit leaves it), it first submits one empty batch that consumes that acquire's semaphore signal. A frame still open (the program never called `VK_EndFrame`) is abandoned first, with one warning, and its signal is consumed the same way. Its only wait is then `vkDeviceWaitIdle`: it waits for no fence, so a fence left unsignalled cannot hang it, and the idle covers only work already submitted (on a really lost device the driver ends it with an error). The forced test below requires it to finish within 5 s.
3. `VK_Init(ctx, info)` with the same `VkInitInfo`. The latch is clear again.
4. Create your objects again.

The `device_lost` smoke scenario forces this through `VK_DebugInject` and checks it: `VK_EndFrame` returns `DeviceLost`, 20 calls of `VK_BeginFrame` each return `DeviceLost` in under 50 ms, `VK_Shutdown` finishes without a leak, and after `VK_Init` on the same window 30 frames pass a pixel check. A real device loss has not been tested.

## Validation

Opt-in with `VkInitInfo::validation = true`. It needs `VK_LAYER_KHRONOS_validation` installed (from the Vulkan SDK on Windows, `vulkan-validationlayers` on Debian and Ubuntu) and `VK_EXT_debug_utils`. Without them `VK_Init` logs a warning and runs without validation. `ctx.validationEnabled` says whether the layer and the module's messenger both exist.

- Warnings and errors from the layer go to the log callback.
- `ctx.validationErrorCount` and `ctx.validationWarningCount` count messages of ERROR and WARNING severity whose type is VALIDATION or PERFORMANCE. GENERAL messages (the loader, for example about another program's broken implicit layer) are logged as `vulkan runtime: ...` and never counted: they describe the machine, not the program. `VK_Init` resets both counts; `VK_Shutdown` keeps them, so a test can read them after teardown.
- Synchronization validation is off by default in the layer. Set the environment variable `VK_KHRONOS_VALIDATION_VALIDATE_SYNC=true` before `VK_Init`, as the test programs do.
- Validation slows every call and changes timing, which can hide a frame race. A fix counts only when it also holds with validation off (`LESSONS.md`, item 12).

## Pipeline cache and shaders

`ctx.pipelineCache` exists from `VK_Init` on. Pass it to `vkCreateGraphicsPipelines_`.

With `VkInitInfo::pipelineCachePath` (UTF-8), the cache is loaded from that file and written back by `VK_Shutdown`. The file is a 32-byte header followed by the driver's data: the 4 bytes `VKPC`, a version (1), the device's vendor ID and device ID, and its 16-byte `pipelineCacheUUID`. A file is used only when the header matches this device and the driver data's own header agrees with it. A missing file starts an empty cache quietly; an empty, short, foreign or damaged file starts an empty cache with one warning and never reaches the driver. The save writes `<path>.tmp` and renames it over the old file, so a crash cannot leave half a file. Nothing is saved after a device loss.

Shaders: programs load their own, from an array with `VK_CreateShaderModule` or from a `.spv` file with `VK_CreateShaderModuleFromFile`. The words must be a whole SPIR-V module (magic number, whole instructions, a capability, memory model and entry point); anything else is refused with an error line before the driver sees it.

The module's own shaders (the HDR encode pair) are embedded as `shaders/*.spv.inc` arrays, so no program needs `glslc`. After changing a `.vert` or `.frag`, regenerate them:

```
python tools/compile_shaders.py shaders [--glslc PATH]
python tools/compile_shaders.py shaders --check
```

`--check` compiles and compares with the committed files and writes nothing. Exit codes: 0 equal (or written), 1 a difference or compile error, 2 bad arguments, 77 `glslc` not found (the test scripts report this as SKIP).

## Test support in the library

These ship in every build so the tests can drive the real code. A program does not need them.

- `VK_ReadbackFrameRGBA8(ctx, frame, out, w, h)`: asks for a copy of this frame's presented image. `VK_EndFrame` then waits, with no timeout, for the frame's fence after the present, so `out` holds `w * h` RGBA8 pixels (top row first, converted from BGRA) as soon as it returns `Ok`. That is a stall on every such frame and a hang on a hung GPU, which is why it is test support only. It needs `ctx.swapchainTransferSrc` (the surface allows `TRANSFER_SRC` on swapchain images; queried, never assumed).
- `VK_DebugInject(ctx, VkDebugFault)`: arms one fault that fires at the next call of its site and is then disarmed: `FailBeginCommandBuffer`, `RejectSubmit`, `PresentOutOfDate`, `DeviceLostOnSubmit`. `FailBeginCommandBuffer`, `RejectSubmit` and `DeviceLostOnSubmit` replace the real call (`vkBeginCommandBuffer`, `vkQueueSubmit2`) with the failure result, because a failed call executes nothing; `PresentOutOfDate` lets the real present run and then reports its result as `VK_ERROR_OUT_OF_DATE_KHR`. Either way what runs next is the frame code's real failure path.
- `VK_CORE_TEST_FAIL` (environment, read by `VK_Init`). With `command_objects`, `VK_Init` fails part-way through making its command objects, with the device alive, so the cleanup of a partial init can be tested. With `device_optional`, the `vkCreateDevice` attempt that carries any of the program's optional extensions or features reports failure without being made (an attempt without them is not touched), so the retry without them can be tested.
- `VK_DebugLiveAllocationCount(ctx)`: the VMA allocations alive now. For leak checks; it walks VMA's statistics, so not every frame.
- `VK_CORE_DEVICE` (environment, read by `VK_Init`): chooses the GPU. A decimal index into the enumeration order, or a case-insensitive part of the device name. Without it the choice is by score: discrete over integrated over anything else. A value that selects no usable device logs a warning and falls back to the score.

## Using it

1. Copy the whole `vk_core` folder into the program, and the `window` module beside it. The module includes `sys_window.h` by include path; `CMakeLists.txt` and the test scripts expect the window folder at `../window`.
2. Include paths: `vk_core`, `vk_core/third_party` and `window`. The program includes only `vk_core.h`.
3. Windows (MSVC): compile the 11 `.cpp` files listed above with C++17. No define is required: the module compiles without warnings at `/W4` with none. (The test script passes `NOMINMAX` and `_CRT_SECURE_NO_WARNINGS` for its own test files; a program may do the same.) No link library is needed: the loader is opened with `LoadLibraryA`.
4. Linux (CMake): `add_subdirectory(vk_core)` and link `shared_vk_core`. The target puts `vk_core` and `vk_core/third_party` on the program's include path (the window folder only on its own, so a program that includes `sys_window.h` adds `window` itself, as it does when it uses that module) and links `${CMAKE_DL_LIBS}` (`-ldl`, needed only on glibc older than 2.34). `VK_CORE_WINDOW_DIR` names the window folder if it is not `../window`. `VK_CORE_CXX_STANDARD` (empty, 17 or 20) sets the standard; empty means the program's own, with C++17 as the floor. Without CMake: the same 11 files, the same include paths, `-ldl` on old glibc.
5. Set the log callback, create the window, fill a `VkInitInfo` and call `VK_Init`. Ask for the device features and extensions the renderer can use in `optionalFeatures` and `optionalDeviceExtensions`, then check `ctx.features` and `VK_DeviceExtensionEnabled` for what was granted, and fetch extension functions with `ctx.vkGetDeviceProcAddr_`. Call `VK_RequestSwapchainRecreate` from `OnResize`. Run frames as in the example above. Destroy your objects, then `VK_Shutdown`, then the window.
6. If the program uses `VkFrameArena` or `VkDescriptorRing`, call their `BeginFrame` after each `Ok` from `VK_BeginFrame` and their `Shutdown` before `VK_Shutdown`.

## Tests

Windows (MSVC; builds into `tests\build\`):

```
tests\build_and_run.bat [c++17|c++20] [novalidation]
```

Linux (CMake and Ninja; builds into `~/build/vk_core`, or `VK_CORE_BUILD_DIR`). From Windows through WSL:

```
wsl.exe -d Ubuntu -- bash -lc "cd /mnt/c/path/to/this/repo/vk_core && bash tests/build_and_run_linux.sh"
```

or on a Linux box `bash tests/build_and_run_linux.sh [c++17|c++20] [novalidation]`. The Linux build needs the `window` module's packages (see `window/README.md`) plus a Vulkan loader (`libvulkan1`) and, for the validation half, `vulkan-validationlayers`.

Both scripts run the programs below. The Windows script builds them as `tests\build\cpu_tests.exe`, `headless_tests.exe` and `smoke.exe`; the CMake build (Linux) names them `vk_core_cpu_tests`, `vk_core_headless_tests` and `vk_core_smoke`. The summary lines use the short names.

- `readme_example`: compiles `tests/readme_example.cpp`, the "Frame loop" example, with warnings as errors (MSVC `/W4 /WX`; the CMake target `vk_core_readme_example` with `-Werror`). Compile only.
- `cpu_tests`: no GPU. The present-mode rule and the frame-limiter rule, the pipeline table, `hdr_math.h`, the HDR encode values, the arena arithmetic, and the stage and access masks `VK_CmdImageBarrier` and the core's swapchain acquire barrier record for every layout pair the module uses (recorded into a capture function, bit for bit).
- The shader check: `tools/compile_shaders.py --check` on `shaders` and `tests/smoke_shaders`. SKIP when `glslc` is not on PATH.
- `headless_tests` (`headless_tests.cpp` with `headless_device_tests.cpp`): a GPU, no window. Init and shutdown twice, two contexts at once, `VK_NeedsFrameLimiter` false without a swapchain, a failed init and re-init, device choice by `VK_CORE_DEVICE`, optional device features and extensions and the retry without them (`VK_CORE_TEST_FAIL=device_optional`), buffers, textures and every mip level read back, `VK_CreateImage` (depth, 4x MSAA, a clamped sample count, mips, the aspect taken from the format and a wrong aspect refused), a `VK_BeginFrame` and `VK_EndFrame` re-entered from inside `VK_EndFrame` (through the log callback) and refused, barriers from `UNDEFINED` on a reused depth and colour image, upload batches, deferred destroy, shader modules, bad pipeline cache files, `VkFrameArena`, `VkDescriptorRing`, HDR levels, leak checks. SKIP when there is no Vulkan 1.3 device.
- The smoke test: one small window per scenario, each in its own process, each checking real pixels through `VK_ReadbackFrameRGBA8`. `--list` names them: `clear`, `triangle`, `depth`, `msaa`, `msaa_clamped`, `lazy_suspend`, `resize`, `recreate_storm`, `minimized`, `present_modes`, `pipeline_key`, `screen_pass_defaults`, `hdr_test_mode`, `hdr_toggle`, `hdr_on_unavailable`, `abandon_begin`, `abandon_submit`, `present_out_of_date`, `device_lost`, `missed_end_frame`, `reentrant_frame`, `shutdown_mid_frame`, `reinit_with_window`, `upload_mid_frame`, `swapchain_image_accessor` (the last two are in `tests/smoke_scenarios_port.cpp`). On Linux each runs once on X11 and once on Wayland.
- Then `headless_tests` and every scenario again with `--validation` (synchronization validation on); any validation error fails the run. Without the validation layer installed each of these reports SKIP ("validation layer not installed", exit code 77), not PASS.

Each run ends with one PASS, FAIL or SKIP line per program and a total; the exit code is 1 on any FAIL. A scenario SKIPs, with the reason, when the desktop will not bring its window to the front uncovered, when the surface does not allow `TRANSFER_SRC`, or for a named device or platform limitation (no 4x MSAA; `minimized` on Wayland, where a client cannot minimize itself through the window module, and on X11 when the window manager does not report the window iconified within 2 s). The smoke windows appear on the desktop for a moment each; do not use the desktop during the run.

Not automated. Do these by hand when the frame, swapchain or HDR code changes:

- A real HDR10 display: `hdrRequest` 1 and 2, the picture's brightness, the HDR10 metadata, and auto mode following HDR being switched on and off on the desktop (`VK_HdrNeedsSwapchainRecreate(ctx, true)`).
- The HDR10 swapchain-create retry (a surface that lists HDR10 but will not create it).
- Unplugging the monitor the window is on, windowed and fullscreen.
- Two monitors, moving the window between them.
- A real device loss (for example a driver reset), followed by the recovery sequence above.
- SteamOS, in Game Mode and Desktop Mode.
- A Wayland window that is fully covered, with FIFO. A compositor may stop handing out images to a window nobody sees; the acquire's 1 s timeout may then give one warning and one frame per second until the window shows again. Untested.

## What has been tested, and what has not

State on 2026-12-11:

- Windows 11 on one NVIDIA GPU (GeForce RTX 4070 Ti): every test, C++17 and C++20, with and without the Khronos validation layer (1.4.363, synchronization validation on), 0 validation errors and 0 warnings; 56 passed, 0 failed, 0 skipped per standard (`glslc` was on PATH, so both shader checks ran and matched), and 30 passed for the run without validation alone. `minimized` passes there. That GPU offers 8x MSAA and lists no HDR10 surface format on the display used.
- Linux only on lavapipe (Mesa's CPU Vulkan driver) under WSLg, on both the X11 backend (XWayland) and the Wayland backend (Weston), with and without validation, 0 validation errors; 100 passed, 0 failed, 6 skipped (the two shader checks, and `minimized` on both backends with and without validation).
- HDR: only test mode and the SDR fallback of "on" have run. The PQ encode itself is checked only through its CPU mirror in `hdr_math.h`.
- Device loss: only the forced one above.

Not tested: a real HDR10 display, auto mode's display query, a real device loss, unplugging a monitor, two monitors, a real Linux GPU driver (Mesa RADV or ANV, NVIDIA on Linux), SteamOS, AMD and Intel GPUs, and the `minimized` scenario on Linux. On X11 the test asks the X server to iconify the window and SKIPs when the window manager does not report it iconified within 2 s; WSLg's window manager ignores the request, so the full path has not been observed on Linux. On Wayland it SKIPs because a client cannot minimize itself through the window module. The shader re-compile check SKIPs wherever `glslc` is not on PATH, which was every scripted Linux run; on Windows it ran in the scripted runs of 2026-12-11 and both folders matched.

Written but never run by a test: `VkDescriptorRing`'s move to the next pool when an allocation reports `VK_ERROR_OUT_OF_POOL_MEMORY` or `VK_ERROR_FRAGMENTED_POOL` before the pool's set count is reached (the tests only fill pools by count), and `ctx.hdrAvailable` after HDR setup fails and falls back to SDR (no test machine made the encode pass, the scene image or the HDR10 swapchain fail). The retry of `vkCreateDevice` without the optional items has run only with the forced failure (`VK_CORE_TEST_FAIL=device_optional`), never after a real one. Of the refusals while `VK_BeginFrame` or `VK_EndFrame` runs, only those of `VK_BeginFrame` and `VK_EndFrame` themselves are tested; the screen-pass calls' and `VK_RecreateSwapchain`'s use the same flag and have not run. The fallback when a stale frame's command buffer cannot be retired has run through the cap (`missed_end_frame`), not through a failed allocation. The validation half's SKIP without the layer ("validation layer not installed") was checked by hand by hiding the layer, not in a scripted run.

## Rules and traps

- One owner thread per context: every call on a context, and its arena and ring, from one thread. Several contexts in one process are supported; each loads its own function pointers and its own loader handle (tested headless with two at once).
- Do not copy a `VkContext`, and do not move one while it is initialized: the validation messenger holds its address. `VK_Init` on a context in use fails and logs.
- `VK_NO_PROTOTYPES`: call `ctx.vkXxx_`, never `vkXxx`. A few entries are optional and may be null: `vkCmdBlitImage_`, `vkGetPhysicalDeviceFormatProperties_`, `vkCmdCopyImageToBuffer_`, the five timestamp-query entries, `vkSetHdrMetadataEXT_` and the two debug-utils entries. Surface and swapchain entries are null on a headless context.
- Include `vk_core.h` before any other Vulkan header. A system `<vulkan/vulkan.h>` included first wins the include guard: its prototypes are then declared, and it may be another header version than the vendored one the module was built with.
- `VK_EndFrame` must follow every `Ok` from `VK_BeginFrame`. After `Skipped`, record nothing and call nothing else that frame. A missed `VK_EndFrame` is recovered: the next `VK_BeginFrame` logs one error line, abandons the stale frame (nothing of it is submitted), retires its command buffer (below), rebuilds the frame slots and the swapchain, and goes on. From then on every call with the stale `VkFrame` is refused with one error line (`VK_EndFrame` returns `Skipped`, or `DeviceLost` once the loss is latched). The same holds for a `VkFrame` that did not come from the matching `VK_BeginFrame` (built by hand, zeroed): `VK_EndFrame` refuses it and the open frame stays open, so the next `VK_BeginFrame` abandons and recovers that frame. `VK_Shutdown` with a frame still open abandons it first, with one warning.
- Guard the frame function against re-entry, as the example does with `inFrame`. The module contains a re-entry as far as it can, and no further. A `VK_BeginFrame` or `VK_EndFrame` (or a screen-pass call, or `VK_RecreateSwapchain`) made while `VK_BeginFrame` or `VK_EndFrame` is running, from a callback inside them, is refused: `Skipped` or nothing, one error line, nothing abandoned. A frame function re-entered between those calls (a modal-loop callback that draws while the outer frame is half recorded) starts a frame that recovers the outer one as a missed `VK_EndFrame`. The recovery retires the outer frame's command buffer: its slot gets a fresh one from the same pool, and the module never resets, records into or submits the old one again, however many inner frames run before the outer code resumes; it is freed with the pool at `VK_Shutdown` (so `ctx.cmdBuffers[slot]` changes; use `VkFrame::cmd`). The outer code's later `VK_*` calls with its stale `VkFrame` are refused. At most 16 command buffers are retired per context (a program that re-enters every frame through a long drag reaches that); past the cap, or if the allocation fails, the log says so at that recovery, the stale buffer stays in its slot, and only the recovering frame itself is kept off it (it runs on the other slot): a second inner frame then reuses it. What the module cannot stop: draws the outer code records straight into its stale command buffer (`f.cmd` with `ctx.vkCmd*_`) after the re-entry. That buffer is never submitted, so nothing reaches the GPU, but if it already refers to the swapchain image or the screen attachments (a screen pass was open), the recovery has replaced them, the buffer is invalid, and recording into it is invalid use that validation may report. The error lines in the log say where it happened.
- A failure that keeps coming back and is not `OUT_OF_DATE` (for example `VK_ERROR_SURFACE_LOST_KHR`, or a swapchain recreate that keeps failing) makes `VK_BeginFrame` return `Skipped` every frame, with an error line each time. To the program that looks like a minimized window. Watch the log; the recovery is `VK_Shutdown` and `VK_Init`.
- `VK_UpdateTexture` submits its upload and waits for it on every call, so calling it every frame serialises the CPU and the GPU. Inside a frame it runs before the frame's own command buffer (which is submitted at `VK_EndFrame`), so draws already recorded this frame sample the new pixels, not the old ones.
- The swapchain and its views are private. Draw through the screen pass and `VK_FrameTargetView`; never keep a frame target view across frames, because a recreate replaces it. Readback and capture code reaches the images through `VK_SwapchainImage`, for the frame at hand only, and returns the image to `COLOR_ATTACHMENT_OPTIMAL` before `VK_EndFrame` if it moved it.
- `VK_RecreateSwapchain` and `VK_SetHdrRequest`'s recreate are between frames, never inside one.
- Optional device extensions: list each one's dependencies too. A failed device creation with optional items drops all of them at once (one warning), so check `ctx.features` and `VK_DeviceExtensionEnabled`, never the request.
- Pipelines: choose them by `VK_ActivePipelineKey(ctx)`. A pipeline built for the swapchain format breaks the moment HDR or MSAA changes the frame target.
- Per-frame helpers are the owner's: call their `BeginFrame` after `VK_BeginFrame`. The core does not reset them.
- `VK_CmdImageBarrier`'s `SHADER_READ_ONLY` covers vertex and fragment shaders only. For compute, tessellation or geometry stages write your own barrier. Layouts it does not know fall back to `ALL_COMMANDS`. Only `PRESENT_SRC` to `COLOR_ATTACHMENT` gets the swapchain acquire masks (no source access); `UNDEFINED` to `COLOR_ATTACHMENT` waits for the image's earlier colour writes like every other transition from `UNDEFINED` (`LESSONS.md`, item 17).
- `VK_ReadbackFrameRGBA8` stalls the frame that asks for it. Test support only.
- `VkFrameArena` and `VkDescriptorRing` own VMA buffers and pools: `Shutdown` them before `VK_Shutdown`, or `VK_Shutdown` logs a leak.
- Log lines are cut at 2,047 characters.
- On Windows the loader is opened with `LoadLibraryA("vulkan-1.dll")`, which follows the default DLL search order: a `vulkan-1.dll` in the program's own folder is found before the system one.
- Coverage and font atlases (anything that stores alpha or coverage, not colour) are UNORM, not sRGB: use `VK_CreateTextureRGBA8_UNORM_FromPixels` for them (`LESSONS.md`, item 11).
- If the module lacks something (another queue, compute pipelines, a present fence), extend it here, keep the tests passing, and copy it out. Do not start a second Vulkan core in a program.

## Licence

The module's own files are MIT (`LICENSE` at the repository root). Two vendored parts keep their own terms; copy their notices with the module:

- `third_party/vk_mem_alloc.h`: Vulkan Memory Allocator 3.5.0, Advanced Micro Devices, MIT. The licence text is `third_party/VMA_LICENSE.txt`.
- `third_party/vulkan/` and `third_party/vk_video/`: Khronos Vulkan-Headers, header version 309. Each header's licence line is `SPDX-License-Identifier: Apache-2.0`. `third_party/vulkan/LICENSE.txt` is the Vulkan-Headers repository's notice: its files are Apache-2.0 or MIT.

`utf8conv.h` is a copy of this repository's `utf8conv` module and keeps its public-domain terms (The Unlicense).

## Vendoring

Copy the whole folder and keep it identical to this master. Change the master first, run both test scripts, then copy it out. `utf8conv.h` follows the `utf8conv` master and must stay byte-identical to it.
