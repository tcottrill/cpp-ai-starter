# vk_core: why the frame code is the way it is

Each item below is a real failure from the programs this module was extracted from, or a rule found while building it. Each says what went wrong (symptom), the fix that looks right and is not (wrong fix), and what the module does instead (right fix). Where a test in `tests/` shows the behaviour, the item names it: a smoke scenario (`tests/smoke_main.cpp`), a headless test function (`tests/headless_tests.cpp` or `tests/headless_device_tests.cpp`) or a CPU test (`tests/cpu_tests.cpp`).

Read this before changing `vk_frame.cpp`, `vk_screen_pass.cpp`, `vk_swapchain.cpp` or `VK_CmdImageBarrier`. Several of these fixes look redundant. They are not.

A rule that runs through all of them: many frame races only show when two frames are really in flight and the timing is tight. A test that passes once proves little; a test that passes with and without the validation layer, many times, proves more.

## 1. Reset the frame slot's command buffer, never the pool

- Symptom: the program runs for a few frames, then a submit returns `VK_ERROR_DEVICE_LOST`. It starts once the frames get heavier (more UI, a busier scene) and goes away with validation on.
- Wrong fix: `vkResetCommandPool` at the start of each frame, "to be safe".
- Right fix: reset only the slot's own command buffer, `vkResetCommandBuffer`. A pool reset resets every command buffer in the pool to the initial state, including the other frame slot's, which may still be executing; resetting a pending command buffer is invalid. The fence wait at the top of `VK_BeginFrame` proves this slot's buffer is idle and nothing more. The frame pool is created with `RESET_COMMAND_BUFFER`. (`VK_BeginFrame` in `vk_frame.cpp`.)
- Test: no test can force the race. Every smoke scenario runs two frames in flight through this path, with and without validation.

## 2. Acquire and release barriers use different masks

- Symptom: `VK_ERROR_DEVICE_LOST` on the second use of a frame slot: the first frame renders, the next submit dies. It vanishes under validation.
- Wrong fix: one catch-all mask set (`ALL_COMMANDS`, `MEMORY_READ | MEMORY_WRITE`) for both the transition into `COLOR_ATTACHMENT_OPTIMAL` and the one back to `PRESENT_SRC`.
- Right fix: masks that follow the direction. The acquire transition has `COLOR_ATTACHMENT_OUTPUT` as source stage with no source access (the acquire semaphore's wait at that stage orders it after the presentation engine) and `COLOR_ATTACHMENT_WRITE` as destination access, so the layout transition is ordered before, and visible to, the frame's colour writes. The release transition makes the colour writes available and goes to `BOTTOM_OF_PIPE` with no destination access: the presentation engine is ordered by the `renderFinished` semaphore, not by the barrier. The first use of a swapchain image in a frame transitions from `UNDEFINED`, never from `PRESENT_SRC`: a new swapchain's images were never presented, and the first open clears anyway. That first transition is the module-private `VkInternal_CmdSwapchainAcquireBarrier`, called only for an acquired swapchain image (the frame target and the HDR encode's output); the public `VK_CmdImageBarrier` keeps the acquire masks for `PRESENT_SRC` to `COLOR_ATTACHMENT` only (item 17 says why). The release is `VK_CmdImageBarrier`'s `COLOR_ATTACHMENT` to `PRESENT_SRC`. (`vk_upload.cpp`; `VkInternal_FrameTargetAcquire` and `VK_EndFrame` in `vk_frame.cpp`; `VkInternal_HdrEncode` in `vk_hdr.cpp`.)
- Test: every smoke scenario under `--validation` with synchronization validation on. `barrier_masks` (CPU) pins both mask sets bit for bit.

## 3. `renderFinished` belongs to the swapchain image, not to the frame slot

- Symptom: a semaphore is signalled again while the presentation engine may still be waiting on it from an earlier present. That is invalid, and how it shows depends on the driver: from nothing at all to stalls or a lost device.
- Wrong fix: one `renderFinished` semaphore per frame slot, next to `imageAvailable` and the fence.
- Right fix: one per swapchain image. A slot comes round again (2 slots) while the presentation engine may still be waiting on the semaphore that the last present of that slot used; the image index, not the slot, says which present is done. `imageAvailable` and the fence stay per slot. The per-image semaphores are recreated with the swapchain. (`renderFinished` in `vk_internal.h`; `BuildSwapchain` in `vk_swapchain.cpp`.)
- Test: every smoke scenario (3 swapchain images on the Windows test machine, 5 on lavapipe, 2 slots), with validation.

## 4. Reset the fence only just before the submit; a rejected submit skips the present

- Symptom: after a frame fails half-way (the command buffer will not begin, the submit is rejected), the next `VK_BeginFrame` hangs for ever in its fence wait.
- Wrong fix: reset the slot's fence right after the wait at the top of the frame, as most samples do.
- Right fix: `vkResetFences` immediately before `vkQueueSubmit2`, so every path that leaves the frame early leaves the fence signalled. If the submit itself is rejected, the fence is now unsignalled with nothing to signal it and `renderFinished` will never be signalled: skip the present (it would wait for ever) and mark the frame abandoned, so the next `VK_BeginFrame` rebuilds the slots' fences and semaphores (item 18). (`VK_EndFrame`, `AbandonFrame` in `vk_frame.cpp`.)
- Test: `abandon_begin` (`VK_DebugInject` `FailBeginCommandBuffer`) and `abandon_submit` (`RejectSubmit`): the bad frame returns `Skipped`, no call blocks longer than 1 s, the slots are rebuilt exactly once, and 30 frames then pass a pixel check.

## 5. Rebuild the frame slots' semaphores after an OUT_OF_DATE present

- Symptom: after a present returns `VK_ERROR_OUT_OF_DATE_KHR` (a resize, a display change), the frame slots' semaphores are in a state the program cannot know, and reusing them is invalid.
- Wrong fix: recreate only the swapchain. (The older code had a separate "recreate the sync objects" call for this, and one of the two programs never made it.)
- Right fix: when `vkQueuePresentKHR` returns `VK_ERROR_OUT_OF_DATE_KHR`, treat the state of the frame slots' semaphores as unknown. The recreate at the next `VK_BeginFrame` waits for the queue and rebuilds every slot's `imageAvailable` semaphore and fence (fences created signalled) inside the same recreate, so it cannot be forgotten. `SUBOPTIMAL` from acquire or present only schedules a recreate: the image is still good. (`VK_EndFrame` in `vk_frame.cpp`; `RebuildSlotSync` and `VkInternal_Recreate` in `vk_swapchain.cpp`.)
- Test: `present_out_of_date` (the frame returns `Ok` with the recreate and rebuild scheduled; the next `VK_BeginFrame` does each exactly once; 30 frames pass). `recreate_storm` requests 60 recreates in a row and also rebuilds the slots on every tenth.

## 6. Per-frame data goes in per-slot buffers, appended within the frame

- Symptom: UI or text is garbled every other frame, or a submit fails with `VK_ERROR_DEVICE_LOST`. A second symptom: when a renderer is flushed twice in one frame, the first batch draws the second batch's vertices. Validation does not catch either: the GPU reads legal memory, just the wrong bytes.
- Wrong fix: one shared mapped vertex buffer, rewritten from offset 0 for every frame, or for every flush.
- Right fix: one buffer per frame slot, filled by a write head that only moves forward within the frame, so two flushes in one frame land in different ranges and the other slot's data is never touched while the GPU reads it. When the buffer is too small, make a larger one and defer the old one (it is destroyed after that slot's next fence wait), so ranges handed out earlier in the frame stay valid. This is `VkFrameArena`. (`vk_frame_alloc.cpp`.)
- Test: `frame_arena` (headless): offsets, alignment, growth mid-frame with earlier ranges intact, separate slots, rewind at `BeginFrame`.

## 7. Never destroy a descriptor pool inside a frame

- Symptom: a renderer that allocates one descriptor set per draw silently drops every draw past a fixed count. The program looks healthy: no device loss, no validation message, one easily missed "pool exhausted" log line.
- Wrong fix: when the pool runs out mid-frame, destroy it and create a bigger one. The command buffer being recorded still holds bindings from that pool; destroying it is undefined behaviour that works on some drivers and corrupts state on others.
- Right fix: per frame slot, a chain of pools. When one is full, take the next or create one; pools are reset (never destroyed) at the slot's next `BeginFrame`, after the fence wait. This is `VkDescriptorRing`. (`vk_frame_alloc.cpp`.)
- Test: `descriptor_ring` (headless): 10 sets from 4-set pools make 3 pools, a reset reuses them, a busier frame adds one and keeps it, slots are independent.

## 8. Choose pipelines by the open pass, never by the swapchain format

- Symptom: a pipeline that worked stops working (validation error, or nothing drawn) when HDR output switches on, MSAA is turned on, or a depth buffer is added.
- Wrong fix: build each pipeline once for `ctx.swapchainFormat`.
- Right fix: under dynamic rendering a pipeline is tied to the colour format, depth format and sample count of the pass it draws into. Whoever opens a pass sets `ctx.activeColorFormat`, `activeDepthFormat` and `activeSamples` and resets them when it closes; renderers look their pipeline up by `VK_ActivePipelineKey(ctx)` in a `VkFormatPipelines`. (`VkInternal_OpenScreenPass` in `vk_screen_pass.cpp`; `vk_format_pipelines.h`.)
- Test: `pipeline_key` (the key is empty outside passes and `{frameFormat, depth, 4}` inside, through begin, suspend, resume and ensure); `hdr_test_mode` (inside the screen pass the key is the float scene format).

## 9. Open the screen pass lazily: clear on the first open, load after

- Symptom: on a tile-based GPU, a fixed cost of several milliseconds a frame, the same in every program. Measured in one source program on a small-board computer's GPU: about 4.2 ms a frame for one suspend and resume with their barriers.
- Wrong fix: open the screen pass in `VK_BeginFrame`, then suspend it for the offscreen work and resume it. On a tile GPU every pass boundary writes every tile to memory and reads it back, just to keep a framebuffer that was cleared and not yet drawn to.
- Right fix: `VK_BeginFrame` opens no pass. `VK_EnsureScreenPass` opens it when something first draws to the screen; the first open of the frame clears, any later open loads. A frame that never opened it gets a clearing pass in `VK_EndFrame`. (`vk_screen_pass.cpp`.) With MSAA the saving does not apply: see the README, "Screen pass, depth and MSAA".
- Test: `lazy_suspend` (1x and 4x): draw the left half, suspend, an offscreen pass, resume, draw the right half; the left half must still be there, so the resumed pass loaded.

## 10. An upload keeps its staging buffers and half-built textures until its submit has run

- Symptom: a batch collects many texture creations into one submit. A staging buffer freed (or a half-built texture destroyed) while the batch that uses it has not run yet makes the GPU read freed memory: garbage textures or a lost device.
- Wrong fix: free the staging buffer as soon as the copy is recorded.
- Right fix: while an upload or batch is recording, the module's own objects (staging buffers, the parts of a texture that failed half-way) wait in a list owned by that upload and are destroyed only after its fence wait. Objects the program defers during the upload wait for it too, then go on to the frame lists, because a frame in flight may still use them. (`SubmitAndWait` in `vk_upload.cpp`; `VkInternal_UploadCompleted` in `vk_memory.cpp`.)
- Test: `upload_batch` (headless): 8 textures and one destroyed texture in a nested batch, exactly one submit, every texture read back correct.

## 11. Coverage and font atlases are UNORM, not sRGB

- Symptom: anti-aliased glyph edges look too dark or too bright.
- Wrong fix: load every RGBA8 texture as `_SRGB` "because colours are sRGB".
- Right fix: a texture that stores coverage or alpha (font atlases, masks) is `R8G8B8A8_UNORM`, so the sampler does not decode it. `VK_CreateTextureRGBA8_UNORM_FromPixels` is there for that. Colour art stays `_SRGB`.
- Test: none for the rule itself (it is the program's choice). `texture_srgb_wrapper` checks that the sRGB shorthand really makes an `_SRGB` texture.

## 12. Validation can hide timing bugs

- Symptom: a frame race disappears when validation is switched on and comes back when it is off.
- Wrong fix: count the bug as fixed because the validation run is clean.
- Right fix: validation slows every call enough to change the timing. A fix counts only when it also holds with validation off, run more than once.
- Test: both test scripts run the headless tests (`headless_tests.exe`, `vk_core_headless_tests` on Linux) and every smoke scenario first without validation, then with it (`novalidation` runs the first half alone, for repeats).

## 13. Wayland sends no OUT_OF_DATE on a resize

- Symptom: on Wayland the picture stays at the old size, stretched or cropped, after the window is resized.
- Wrong fix: rely on `VK_ERROR_OUT_OF_DATE_KHR` from acquire or present to start the recreate, as on Windows and X11.
- Right fix: the program calls `VK_RequestSwapchainRecreate` from `IWindowEvents::OnResize`; the next `VK_BeginFrame` recreates. On Wayland the surface leaves the extent open (`currentExtent` is 0xFFFFFFFF), so the size comes from the window's drawable. Harmless elsewhere. (`VK_RequestSwapchainRecreate`, `SurfaceExtent` in `vk_swapchain.cpp`.)
- Test: `resize`, run on the Wayland backend by `tests/build_and_run_linux.sh`: three sizes, and each time the swapchain extent equals the drawable.

## 14. `TRANSFER_SRC` on swapchain images is queried, not assumed

- Symptom: swapchain creation fails, or is invalid, on a surface that does not offer `TRANSFER_SRC` usage, because a screenshot or readback path asked for it unconditionally.
- Wrong fix: always add `VK_IMAGE_USAGE_TRANSFER_SRC_BIT` to the swapchain usage.
- Right fix: add it only when `supportedUsageFlags` lists it, and say so in `ctx.swapchainTransferSrc`. `VK_ReadbackFrameRGBA8` refuses when it is false. (`BuildSwapchain` in `vk_swapchain.cpp`.)
- Test: every pixel check in the smoke test. The harness's `ReadbackRefused` turns a refusal into a SKIP only when the surface really lacks `TRANSFER_SRC`, and into a FAIL otherwise. No test machine lacked it, so the refusal path itself has not run.

## 15. `VK_Init` resets the context by assignment, not `memset`

- Symptom: the second `VK_Init` in one process (after a device loss, or a settings change that needs a new device) starts from a broken context: a leaked or corrupted heap block, or a crash.
- Wrong fix: `memset(&ctx, 0, sizeof ctx)` to clear the context. It holds a `std::vector` (the command buffers), and zeroing a live one corrupts it.
- Right fix: `ctx = VkContext{}`, which also restores every default. `VK_Shutdown` resets the same way, keeping only the two validation counts, so the same struct can be initialized again. A failed `VK_Init` cleans up through `VK_Shutdown` and leaves the context reset.
- Test: `init_shutdown_twice`, `two_contexts` and `failed_init_then_reinit` (headless, with `VK_CORE_TEST_FAIL=command_objects`); `reinit_with_window` (six init and shutdown cycles on one window) and `device_lost`.

## 16. One pacer: FIFO or a frame limiter, never both

- Symptom: stutter that looks random: a long frame followed by a 2 ms one, acquire calls that take up to 46 ms, and audio running dry. Measured in one source program with vsync on (FIFO) and its own frame limiter running.
- Wrong fix: keep both. On the driver where this was measured, FIFO blocked not in the present but in the next frame's acquire, and that wait landed after the limiter had already slept. Two pacers on slightly different clocks then collide at random.
- Right fix: decide by the mode actually chosen, `ctx.presentMode`, not by the preference. FIFO paces the loop: run no limiter. MAILBOX and IMMEDIATE never block: run a limiter, or the loop renders thousands of frames a second. The preference alone does not tell: `VkPresentPref::LowLatency` with vsync falls back to FIFO where the surface offers no MAILBOX, and `Strict` without vsync picks IMMEDIATE. Check again after every swapchain recreate. The module answers it: run the limiter while `VK_NeedsFrameLimiter(ctx)` is true, asked each frame (false for FIFO and FIFO_RELAXED, and while there is no swapchain). (`vk_present_policy.h`, `VK_PresentModeNeedsLimiter`.)
- Test: `present_modes` checks the mode chosen for every `vsync` and `presentPref` combination against the rule. The stutter itself is not tested.

## 17. A transition from UNDEFINED must still wait for earlier writes

- Symptom: synchronization validation reports `WRITE_AFTER_WRITE` on a depth image, or a program's own colour target, that is cleared every frame. Without validation, rare corruption of that image.
- Wrong fix: give every transition from `UNDEFINED` an empty source (`NONE`, no access), on the reasoning that the old contents are being thrown away. The same mistake in another form: give `UNDEFINED` to `COLOR_ATTACHMENT` the swapchain acquire masks (no source access) for every image. Those masks are right only for an image the presentation engine just handed back, whose previous use the acquire semaphore orders; `VK_CmdImageBarrier` once did this for every colour image, and the core had to write its own barrier for its MSAA and HDR scene images to get around it (item 19).
- Right fix: `UNDEFINED` discards the contents, not the ordering. An image used by both frames in flight (one shared depth image, an offscreen colour target) must not be written by this frame before the previous frame's writes in the same stages have finished. `VK_CmdImageBarrier` takes the destination layout's own stage and writes as the source when the old layout is `UNDEFINED`, for every new layout, `COLOR_ATTACHMENT` included. Only the core's transition of an acquired swapchain image keeps the acquire masks, through its own private function (item 2). (`vk_upload.cpp`.)
- Test: `undefined_barrier_orders_reuse` and `undefined_barrier_orders_colour_reuse` (headless): one depth image, and one colour image, cleared in two back-to-back submits, each after an `UNDEFINED` transition. Synchronization validation reports the hazard if the barrier waits for nothing: with the old acquire masks put back as an experiment, the colour test reported `WRITE_AFTER_WRITE` on the layout transition against the previous submit's `storeOp` write. `sync_validation_active` proves the hazard detection is really on; `barrier_masks` (CPU) pins the masks; `lazy_suspend` clears its offscreen target from `UNDEFINED` every frame under validation.

## 18. Consume a pending acquire signal before destroying its semaphore

- Symptom: none that a test shows. Validation does not track semaphore signals that come from the presentation engine, so this was found by reading the code.
- Wrong fix: after an abandoned frame (items 4 and 5), wait for the queue to go idle and destroy the slot's `imageAvailable` semaphore. The acquire signalled it and nothing waited on it; that signal comes from the presentation engine, which a queue idle does not order, so the semaphore can be destroyed with its signal still pending.
- Right fix: submit one empty batch that waits on that semaphore, then wait for the queue. The signal is consumed on the queue and the idle covers it. This runs before the slot rebuild at the next `VK_BeginFrame`, and in `VK_Shutdown` before its device idle, because a program may shut down right after an abandoned frame (a device loss does exactly that). (`VkInternal_ConsumeAbandonedAcquire` in `vk_swapchain.cpp`.)
- Every path that gives up a frame after its acquire records that slot for this: a failed command buffer begin, a failed end, fence reset or submit, a device loss latched before `VK_EndFrame` (its early exit), a missed `VK_EndFrame` found by the next `VK_BeginFrame`, and a frame still open when `VK_Shutdown` is called (the program never called `VK_EndFrame`): `VK_Shutdown` abandons it, with one warning, before its consume step (`VkInternal_AbandonOpenFrame` in `vk_frame.cpp`). The consume step runs once before that and once after, so an earlier abandon's slot is never overwritten by the open frame's; each submit is bounded, and on a lost device it fails at once.
- Test: `abandon_begin`, `abandon_submit`, `missed_end_frame` and `reentrant_frame` run the rebuild path; `device_lost` runs the shutdown path, after a loss at the submit and after a loss latched while a frame is open; `shutdown_mid_frame` shuts down with a frame open (screen pass open, a triangle recorded), within 5 s, and then initializes again on the same window. All are clean under validation, which here proves only that nothing else went wrong: before the shutdown fix `shutdown_mid_frame` was clean under validation too, and only its check for the warning line failed.

## 19. An image shared by both frames in flight is not a swapchain image

- Symptom: synchronization validation reports `WRITE_AFTER_WRITE` on the MSAA colour image's layout transition at the start of a frame.
- Wrong fix: transition the core's MSAA image (or the HDR float scene image) from `UNDEFINED` with the swapchain-acquire masks of item 2. Those masks have no source access, which is right only for an image the presentation engine hands back after an acquire.
- Right fix: these are single images used by both frames in flight. Their first transition of a frame waits for the previous frame's colour writes and resolve (and, for the scene image, the encode pass's read). The MSAA image goes through `VK_CmdImageBarrier`'s general `UNDEFINED` path (item 17), whose masks are exactly the ones the screen pass once wrote out by hand for it. The scene image keeps its own barrier, because its source stage also names `FRAGMENT_SHADER` for the encode's read. (`VkInternal_OpenScreenPass` in `vk_screen_pass.cpp`; `VkInternal_FrameTargetAcquire` in `vk_frame.cpp`.)
- Test: `msaa`, `lazy_suspend` (4x) and `hdr_test_mode` (1x and 4x), with validation. During development the MSAA barrier was swapped for the acquire one as an experiment, and synchronization validation reported the hazard in the smoke test.

## 20. A re-entered frame function must not reach the outer frame's command buffer

- Symptom (found by review, then shown by `reentrant_frame`): a program draws from a window callback (Windows runs a modal loop while the window is dragged, and `OnModalFrame` calls the frame function) without a re-entry guard. The callback arrives while the outer frame is half recorded, and its `VK_BeginFrame` recovers the outer frame as a missed `VK_EndFrame`. The recovery rebuilds the frame slots, which restarts at slot 0; when the outer frame was on slot 0, the inner frame reset, re-recorded and submitted the very command buffer the outer code was still recording into, and the outer code's `VK_EndFrame` then ended whatever frame was open. Worse, a `VK_BeginFrame` made from a callback inside `VK_BeginFrame` itself ran a second recovery in the middle of the first; validation reported a submit waiting on a semaphore with no signal behind it.
- Wrong fix: refuse every `VK_BeginFrame` while a frame is open. A program that really missed one `VK_EndFrame` would then get `Skipped` for ever.
- Right fix, in three parts. (a) A frame call that arrives while `VK_BeginFrame` or `VK_EndFrame` is itself running (a callback the module or the driver makes inside it, such as the log callback or a window message delivered during the present) is refused: `Skipped`, one error line, nothing abandoned. A flag in `VkContextImpl` set and cleared by a scope guard on every path out (`FrameCallScope` in `vk_frame.cpp`); the screen-pass calls and `VK_RecreateSwapchain` refuse too. (b) `VkFrame` carries a serial, and `VK_EndFrame` and every screen-pass call refuse a `VkFrame` whose serial is not the open frame's, without touching frame state, so the outer half of a re-entered frame is harmless at the module boundary. (c) The recovery retires the stale frame's command buffer: the slot gets a fresh buffer from the same pool (stored only on success) and the old one is parked in `VkContextImpl::parkedCmdBuffers`, never reset, freed or submitted by the module again; destroying the pool at `VK_Shutdown` frees it. Running the recovering frame on the other slot is not enough: a modal loop draws several frames inside one callback, the second one comes back to the stale slot, and it would reset and submit the buffer the suspended outer code still holds. The slot switch is kept only as the fallback when the buffer cannot be retired (below), where it still keeps the recovering frame itself off the stale buffer; with a retired buffer it would serve nothing and is not made. The deferred lists stay right because the recovery's recreate has drained every slot, and a slot skipped by the fallback is not waited, so it sets no bit of `pendingSlotsWaited`.
- Cap: at most 16 retired buffers per context (`kMaxParkedCmdBuffers`), because a retired buffer can never be reused (its owner may still record into it) and a program that re-enters every frame through a long drag would otherwise grow the list without bound. Past the cap, or when the allocation fails, the error is logged at each such recovery (two lines when it was the allocation that failed), and the old behaviour applies: the buffer stays in its slot and only the recovering frame avoids it.
- Limit: draws the outer code records directly into its stale command buffer through `ctx.vkCmd*_` after a re-entry are still the program's bug. While the buffer is retired, nothing of it is ever submitted, and recording into it stays valid as long as it names no object the recovery replaced; once it refers to the swapchain image or the screen attachments (a screen pass was open), the recovery's swapchain recreate has made it invalid and recording into it is invalid use. The error lines say where it happened. Guard the frame function against re-entry, as the README example does.
- Test: `reentrant_frame` (smoke): frame A open (slot 0, a viewport recorded), then `VK_BeginFrame` (frame B), from whose log line a third `VK_BeginFrame` is made and refused; A's buffer is the one parked; `VK_BeginScreenPass`, `VK_EndScreenPass` and `VK_EndFrame` with A are each refused with one error line, and `VK_EndFrame(A)` returns `Skipped` with B still open; B and two more complete inner frames run (both slots come round again) and none uses A's buffer; inside the last one the outer code records a viewport into A's buffer and its calls with A are refused again; then 30 frames pass with one slot rebuild in all; 0 validation errors. Before the fix it failed on the inner call (and its validation run reported the semaphore wait); with only the slot switch (the cap set to 0 as an experiment, which is the fallback) it failed on the second inner frame using A's buffer. `missed_end_frame` also runs 20 more missed frames and checks the cap and its error lines. `frame_call_reentry_refused` (headless) re-enters both calls from the log callback inside `VK_EndFrame`.

## Known gaps

### The retired swapchain is destroyed after a queue idle, not a present fence

When the swapchain is recreated, the old one, its image views and its per-image `renderFinished` semaphores are destroyed after `vkQueueWaitIdle` on the one graphics queue (not a device-wide idle). Strictly, only the present fences of `VK_EXT_swapchain_maintenance1` prove that the presentation engine has finished with a `renderFinished` semaphore; a queue idle does not. Waiting for the queue is what common practice does and what this module does. Validation is clean on every recreate path the tests run (`resize`, `recreate_storm`, `present_out_of_date`, `abandon_begin`, `abandon_submit`), but that is not proof. (`VkInternal_Recreate` in `vk_swapchain.cpp`.)

### The barriers before a LOAD re-open are kept on the specification's word alone

Every reopen of the screen pass in a frame (after `VK_SuspendScreenPass`, or a second `VK_BeginScreenPass`) is preceded by a barrier on each attachment, so the earlier rendering instance's stores and MSAA resolve are ordered before this instance's loads. By the Vulkan specification, attachment accesses of two separate rendering instances are not ordered without one. During development these barriers were removed as an experiment and synchronization validation did not report it (`lazy_suspend` and `pipeline_key` stayed clean). They are kept because the specification requires them, not because a test proves them. (`VkInternal_OpenScreenPass` in `vk_screen_pass.cpp`.)
