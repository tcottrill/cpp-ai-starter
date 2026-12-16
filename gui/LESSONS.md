# gui: lessons

Rules a maintainer must not relearn. Each has the symptom, the rule, and where it lives. They come from bugs that were found and fixed while the toolkit was used in a game engine; the tests in `tests\` guard some of them and are named where they do.

## 1. The UI canvas is Y-down, the world is often Y-up

**Symptom.** A widget or a text line shows up mirrored, upside down, or at 60% from the bottom instead of the top; a world object placed next to a button is on the wrong side of it.

**Rule.** `UIContext`, every retained widget, the draw list and the font set use a Y-down canvas: 0,0 is the top left, `Rect2D(x, 648, w, h)` on a 1080 canvas sits about 60% from the top. The projection passed to `Render` is `ortho(0, w, h, 0, -1, 1)`; fonts get `UIFontSet::SetYDownAll(true)`. A program whose game world is Y-up converts once at the boundary (`worldY = canvasH - canvasY`), and never "fixes" the UI to match the world. Anything with its own coordinate convention states it in a header comment before positions are placed.

## 2. Colours are linear

**Symptom.** A theme colour authored from a hex code looks far brighter than the colour picker showed (a linear 0.05 teal comes out as a bright aqua).

**Rule.** The renderers write colours to an sRGB target, so every colour value in a theme, a tint or a style is linear. Author with `SRGB(r, g, b, a)` or `SRGBHex(0xRRGGBB)` (`color_srgb.h`); alpha is never converted. Colour textures are loaded as sRGB; only data textures (masks, lookup tables) are loaded as plain UNORM, and a colour image loaded that way comes back washed out.

## 3. The atlas V rule

**Symptom.** UI sprites are upside down on one backend and right side up on the other.

**Rule.** The sprite renderers put `uv.y` at the top of the screen quad and `uv.w` at the bottom, in both backends. Where the texture was uploaded with row 0 at v = 1 (the usual OpenGL upload with a vertical flip) the atlas cache must store `uv.y = 1 - y/H` and `uv.w = 1 - (y+h)/H`: the larger value first, each axis flipped on its own. Where it was not flipped (Vulkan) it stores `y/H` and `(y+h)/H`. The texture backend reports which with `UITextureBackend::FlippedV()`. Never swap the two values to "keep `v0 < v1`". If a sprite is upside down on one backend only, check the loader, the renderer and the nine-patch guard together.

## 4. Nine-patch cells take negative-direction UVs

**Symptom.** Nine-patch widgets (skinned buttons and panels) vanish completely on the OpenGL backend while Vulkan draws them (every cell is dropped as degenerate).

**Rule.** `AddNinePatch` must accept a sub-rectangle whose V (or U) runs backwards (`sv1 < sv0`) as a valid orientation, because rule 3 produces exactly that on a flipped texture. A source cell is rejected only when its U or V run has zero length, not when the run is negative. Corner cells draw at the source's native pixel size, so a skin authored for a 64 px tall button and drawn into a 30 px tall one has corners that are far too round: reduce the border to about `targetH / sourceH * sourceCornerRadius`.

## 5. Atlas filter belongs to the atlas

`UIAtlas_Register` takes one filter for the whole sheet. To mix smooth and pixel-sharp art from one PNG, register the PNG twice under two names.

## 6. Vulkan: per-frame data goes in per-frame-slot buffers

**Symptom.** `VK_ERROR_DEVICE_LOST` after a few frames, or flicker that validation hides; the first frame is fine and the second is not.

**Rule.** With two frames in flight the CPU writes frame N while the GPU still reads frame N-1. Vertex, uniform and sprite buffers exist once per frame slot (`VkContext::kFramesInFlight`), indexed by the frame index from `SetFrameContext`, never one shared buffer written at offset 0. A slot's buffer grows by calling `VK_CreateBuffer` into the same `VkBufferRes`, which hands the old buffer to deferred destroy (freed after that slot's fence); no program-side list of stale buffers. Do not call a wait-idle to make a destroy safe.

## 7. Vulkan and GL: a second `Render` in one frame appends

**Symptom.** Only part of what was queued appears, or the second batch of text or widgets is drawn with the first batch's vertices.

**Rule.** `Render` can run more than once per frame (two draw lists, a debug overlay). Each buffer keeps a write head that only moves forward during the frame and every draw offsets its first vertex by the head it got. In the Vulkan renderer and the Vulkan font backend the head of a slot is reset to zero by `SetFrameContext`, on every call, after `VK_BeginFrame` has waited on that slot's fence. There is no serial guard in the module: the host calls `SetFrameContext` exactly once per frame, before the first `Render`, and never between two `Render` calls of one frame (that second call would reset the heads and let later draws overwrite vertices earlier draws still read, the symptom above). The GL renderer uses persistent mapped buffers: it appends within one `Render`, and at the start of the next `Render` it waits on a fence for its earlier uploads before it restarts its buffers, so several `Render` calls per frame are safe. The GL font backend appends within a frame and its tail is reset by `OnFrameBegin()` (call it once per frame). Do not "simplify" any of this to one offset-0 write.

## 8. Vulkan: sprite descriptor sets come from a ring and a pool is never destroyed inside a frame

**Symptom.** Nothing draws after widget N (a log line says no sprite descriptor set), or a crash when many skinned widgets are on screen.

**Rule.** Sprite draws take their per-draw descriptor sets from `VkDescriptorRing` (`vk_core`): `BeginFrame(ctx, frameIndex)` once per frame from `SetFrameContext`, `Alloc` per draw, a new pool added when one is full, old pools reset and never destroyed while a frame that used them may be in flight. A null set means skip the draw and log once per frame.

## 9. Vulkan: the frame context is set every frame, the pass is open, and pipelines follow the pass

**Symptom.** `Render` silently draws nothing; or the picture vanishes after HDR output is switched on.

**Rule.** The renderer and the Vulkan font backend do nothing until `SetFrameContext(ctx, cmd, imageIndex, frameIndex)` is called each frame after `VK_BeginFrame`, and they draw into the screen pass the host has open. Pipelines are built per attachment format (SDR format and the HDR scene format) through `vk_pipeline_variants` and looked up for the open pass, never chosen by the swapchain format. The per-frame setup (`SetFrameContext`, which also starts the sprite descriptor ring) belongs in a function that runs once per frame, separate from the one that runs per draw list.

## 10. Text is measured and drawn with the same numbers

**Symptom.** A button is too narrow for its label at a larger text scale, or the label is clipped; text wraps at one width and draws at another.

**Rule.** Widgets measure through the font set and emit a text command that the font backend draws at render time. The scale, font slot and role used to measure must be the ones stored in the command. `theme->textScale` enters both. `ui_inspector_style_test` fails if either side ignores it. Long words wrap by complete UTF-8 codepoints, never by byte, so caret offsets stay valid.

## 11. Draw order: stacking scopes, then layers

**Symptom.** A popup, dialog or tooltip is drawn under the screen behind it, or a window that was clicked to the front stays behind.

**Rule.** Order is: stacking-scope level, scope creation order, layer, `zOrder`, emission order. Layers are widget sub-layers, so anything that paints over a whole screen (a modal dialog, a file picker, a popup, a tooltip) must open a `UIDrawStackScope`; without one its content layer sorts under the screen's front layer. Each draw's clip is resolved in emission order before sorting and re-emitted as one push and pop, so clips are unchanged by the sort. Ranked window scopes keep each window atomic above the legacy scopes; popups stay above windows. `tests\ui_draw_order_test.cpp` states the contract.

## 12. Do not cache a theme in a long-lived local

**Symptom.** A skin or colour set works on one screen and not on another; changing the active theme has no effect on a screen.

**Rule.** The active theme is `g_screenTheme` with its colours mirrored in `g_uiTheme`, both swapped by `SetActiveScreenTheme(name)`. Widgets read them each frame. A `static UITheme` initialised once never sees the change; a screen that needs its own `UITheme` copies it from `g_uiTheme` at the top of its per-frame code.

## 13. Input ownership

**Symptom.** A click that closes a popup also presses the button under it; a key typed into a field also moves the focus; text arrives out of order.

**Rule.** A popup, menu or modal owns input before the controls below it submit: an outside click is consumed, the opening frame's input is suppressed, Escape closes one level, and focus returns to the opener. Text-field focus is published through `UITextInputEvents`. While a field has focus the GUI calls `UIInput_SetNavSuppressed(true)`, which only stores the flag (`UIInput_NavSuppressed()`) and forwards it through the hook; nothing in the GUI reads it, and `actionNav` is not emptied. With no adapter nothing is suppressed. With the input-mapper adapter the flag goes to `InputMapper::SetSuppressed`, which stops the mapper's KEYBOARD bindings from the mapper's next update; gamepad bindings keep working. A host that fills `actionNav` itself must check `UIInput_NavSuppressed()` and leave keyboard-origin actions out while it is set, or arrow keys typed in a text field will move a focus group. A field cannot report a submit while a modal owns input. Characters and edit keys keep arrival order in one queue (a backspace never overtakes the character before it), and Enter submits only the text that came before it. AltGr stays text input. A new or reappearing window draws at once and accepts input from its second frame; this is known and kept.

## 14. Navigation: two sources, kept apart

**Rule.** Raw navigation keys (`UINavigationEvents`) and named actions (`UIInputState::actionNav`, filled by the host or by `UIInputMapperAdapter_Fill`) are separate streams. `UIContext` merges them; widgets that read only actions (`UIFocusGroup` and the modal helper in `ui_modal.h`; `UIContext` reads both streams) ignore a raw key, so a raw arrow key typed in a text field does not move a focus group, and a key the user unbound from `ui_up` does not navigate. Do not merge the streams inside the widgets.

## 15. Layout files and documents

- Window layout is written atomically (`AtomicFile`) after a 0.5 second idle debounce and at destruction; a corrupt or non-finite entry is ignored; `UIWindow_NoSavedLayout` windows are never written. Flush with `FlushLayout()` before exit if you can not rely on the destructor.
- UI documents carry their own canvas size; that is document data and is not changed by `SetCanvasSize`.

## 16. A mutation proof must not crash the suite

**Symptom.** A proof that disables one behaviour reports `expected named assertion did not fail`, though the named check would fail. The mutated program died on an assertion in a later, unrelated test (a const `json` index on a missing key), and its buffered output, with the named FAIL line, was lost.

**Rule.** Tests that read data a mutated build may not produce (a file the editor should have written, a key that may be absent) test with `contains()` / `find()` first and report with `Check`, never index blindly. Run `run_suites.py` with proofs after adding tests to a suite that has them.

## 17. Text looks worse in a new program than in the one it was tuned in

**Symptom.** The same font code, the same font file, and the text is harder, thinner, unevenly spaced, or small on a high-DPI monitor.

**Rule.** The look was in the first program's start-up code (bake quality, snap, kerning), not in the module. A setting tuned by eye belongs in the module as a default with a name (`UIFontQuality`), and every program, the first one included, reads it from there. Bake for the real pixel size (`UIFontQuality::scale`); never stretch a smaller bake.
