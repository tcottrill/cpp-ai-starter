# gui

A C++17 GUI toolkit for programs that draw their own frame: an immediate-mode context (`UIContext`) with windows, menus, popups, text fields, lists, tabs, trees, tooltips and a layout saver; an older set of retained widgets; a draw list with layers and stacking scopes; themes; UTF-8 text editing with undo and clipboard; a JSON UI document system with a runtime and an editor model; an inspector and a style editor; and the text system it draws with (`winfont`: stb_truetype atlas, measure, styled draw). Renderers for OpenGL 4.5 and for Vulkan (on `vk_core`), a texture loader for each, a Win32 platform backend and a Linux platform file are included. MIT, except the two third-party files named under "Licence".

Extracted from a game engine's `ui/` folder and `winfont`; names were kept (`UIContext`, `UIButton`, `GameTextStyles`, files named `ui_*`), there is no namespace.

## Which API to use

- **`UIContext`** (`core\ui_context.h`) is the API for new programs: ID-keyed widget state, `Begin` / `End` per frame, `BeginWindow` / `EndWindow`, `Button`, `Checkbox`, sliders, text fields, combos, list boxes, tabs, menus, popups, images, layout helpers (`SameLine`, columns, indent). The immediate widgets are tested by `ui_context_*` tests.
- **The retained widgets** (`UIButton`, `UISlider`, `UICheckbox`, `UITabs`, `UIRadioGroup`, `UIOptionButton`, `UIScrollBox`, `UIFocusGroup`, `ConfirmDialog`, `UIFilePicker`, ...) are the older API, kept because existing screens use them and because the immediate widgets draw with parts of them. They own their state and emit into a `UIDrawList` you pass them. Do not start a new screen with them.
- **UI documents** (`core\ui_document*.h`): a JSON screen description with a layout resolver, a runtime that draws it through a `UIContext`, undo history and a save/open workflow. Optional.

## Folder layout

```
gui/
  README.md  LESSONS.md
  core/        widgets, UIContext, layout, themes, draw list and draw order, text input,
               UIInputState, UIPlatform interface, documents, inspector, style editor,
               file picker, atomic_file, sys_dir
  font/        winfont: winfont.h, winfont_textbox.h, GL and Vulkan font backends
  backends/    ui_renderer_gl.*  ui_renderer_vk.*  ui_texture_gl.*  ui_texture_vk.*  ui_texture_rows.h
               ui_platform_win32.*  ui_platform_linux.*  ui_input_mapper_adapter.*
  shaders/     GLSL sources, gui_spirv.h (generated), gen_gui_spirv.py
  third_party/ json.hpp, stb_truetype.h
  tests/       native tests, build_and_run.bat, build_and_run_linux.sh
```

The renderers are not called `gui_renderer_*`: file names were not changed when the code left the engine. The engine's own `UIRenderer` facade (a thin switch between the GL and Vulkan renderer, taking an engine render context) is not part of this module. Use `UIRendererGL` or `UIRendererVK` directly.

## Include paths

A program puts these folders on its include path:

| Folder | Why |
|---|---|
| `gui` | `#include "shaders/gui_spirv.h"` in the two Vulkan files |
| `gui\core`, `gui\font`, `gui\backends` | the module's files include each other by bare name |
| `gui\third_party` | `json.hpp`, `stb_truetype.h` |
| `math` | `rect2d.h`, `MathUtils.h`, `color_srgb.h` (all files) |
| `sys_log` | `sys_log.h` (all files) |
| `utf8conv` | `utf8conv.h` (Win32 platform backend) |
| `png_loader` | the two texture files only (`png_loader.h`); its `.cpp` needs `zip_reader` on the path as well |
| `vk_core`, `vk_core\third_party`, `vk_pipeline_variants` | Vulkan files only; define `VK_NO_PROTOTYPES` |
| `input` | the mapper adapter only (`input_mapper.h`) |

No file in the module includes an engine header, a rendering library, `rawinput` or any OS header outside the Win32 platform backend, `atomic_file.cpp` and `sys_dir.cpp`. `tests\check_standalone.py` checks that, and that every include resolves under this table. Defines: `NOMINMAX` on Windows. The language is C++17. Skin files write numbers with `std::to_chars(float)`, which needs MSVC 2019 16.4 or later and g++ 11 or later (an older g++ lacks the floating-point overload). A C++20 build must keep `char8_t` a plain alias (`/Zc:char8_t-` on MSVC; g++ takes `-fno-char8_t`, which the g++ test runner uses for its C++20 mode; a g++ C++20 run has not been tried): the sources put `u8` literals and `path::u8string()` results into `std::string`.

## Files to compile

| Part | Files |
|---|---|
| Core | every `core\*.cpp` (38 files). Compile all of them: the immediate widgets use the retained ones |
| Font | `font\winfont_gl4_impl.cpp`: the one translation unit that defines `WINFONT_IMPLEMENTATION` (stb_truetype and the `winfont` statics). Needed with either renderer |
| OpenGL | `font\winfont_backend_gl.cpp`, `backends\ui_renderer_gl.cpp` |
| Vulkan | `font\winfont_backend_vk.cpp`, `backends\ui_renderer_vk.cpp` |
| Texture loader, OpenGL (optional) | `backends\ui_texture_gl.cpp` (with `backends\ui_texture_rows.h`), plus `png_loader\png_loader.cpp` and `zip_reader\zip_reader.cpp` |
| Texture loader, Vulkan (optional) | `backends\ui_texture_vk.cpp` (with `backends\ui_texture_rows.h`), plus `png_loader\png_loader.cpp` and `zip_reader\zip_reader.cpp` |
| Windows platform | `backends\ui_platform_win32.cpp` (clipboard, cursors, double-click time, modifier keys) |
| Linux platform | `backends\ui_platform_linux.cpp` (in-memory clipboard, cursor shapes through a function the host gives, 0.5 second double-click; no OS header, so it compiles on any system) |
| `input` adapter | `backends\ui_input_mapper_adapter.cpp`, with `input\input_mapper.cpp` and `input\input_names.cpp` |
| Siblings | `sys_log\sys_log.cpp` always; the `vk_core` sources (see its README) for Vulkan |

`gui_spirv.h` is already generated; nothing in `shaders\` is compiled. Libraries: `user32` for the Windows pieces; the Vulkan loader is opened at run time by `vk_core`.

## Sibling modules

| Module | Needed by |
|---|---|
| `math` | everything (`rect2d.h`, `MathUtils.h`, `color_srgb.h`) |
| `sys_log` | everything (`LOG_*`; link `sys_log.cpp`, or provide `Log::write`) |
| `utf8conv` | `backends\ui_platform_win32.cpp` |
| `vk_core`, `vk_pipeline_variants` | the Vulkan files: `backends\ui_renderer_vk.*`, `font\winfont_backend_vk.*`, and `backends\ui_texture_vk.*` (`vk_core` only) |
| `png_loader`, and through it `zip_reader` | the two texture loaders only, `backends\ui_texture_gl.*` and `backends\ui_texture_vk.*` (and the header they share, `ui_texture_rows.h`) |
| `input` | only `backends\ui_input_mapper_adapter.*` |
| `inifile` | the tests (`input_mapper.cpp` is built with it there) |

A host that installs its own `UITextureBackend` needs neither `png_loader` nor `zip_reader`.

## What the host provides

**Both backends**

1. `UIFontSet` and fonts. Create the font backend first and make it winfont's default backend: `winfont::UseGL()` with a current GL context, or `winfont::UseVK(ctx)` after `VK_Init`. Each makes the backend, runs its `Init`, installs it as the process-wide default (owned by `winfont`, deleted by `winfont::Shutdown()`) and returns the pointer, which is what you keep calling `SetFrameContext` and `SetScreenSize` on. Then `UIFontSet::CreateAll()`, `SetYDownAll(true)` and `InitUI` / `InitHUD` / `InitTitle` / `InitDebug` with a TrueType file. Either route works: bind a backend to one font (`Font::SetBackend`) or to a font set (`UIFontSet::SetBackendAll(&backend)`) before baking, or install the default backend as above; baking keeps a bound backend, and a bound backend wins over the default. With neither, `InitFromFile` logs one error line (no font backend is bound and none is installed as the default) and returns false. The module ships no font file. Text roles map to the `ui`, `title` and `debug` fonts. Call `SetQualityAll(UIFontQuality())` before the `Init` calls (see "Text quality and UI scale").
2. Canvas size, every frame. `UIContext::SetCanvasSize(Vec2)`; `UIInputState::BeginFrame(false, logicalW, logicalH)` (the logical size the pointer is mapped into); the renderer's `SetScreenSize(canvasW, canvasH)` and, on Vulkan, the font backend's own `VulkanFontBackend::SetScreenSize(canvasW, canvasH)`. The argument of every `SetScreenSize` is the CANVAS size in UI pixels: the same width and height given to `UIContext::SetCanvasSize`, to `BeginFrame` as the logical size, and used for the projection. It is not the size of the window or the swapchain. The Vulkan viewport and scissor, and the GL scissor, are the canvas size times the framebuffer scale, so passing the real target size as well as a scale applies the scale twice. `SetFramebufferScale(sx, sy)` on the renderer and on the font backend (call it before `Render`) carries the ratio of real target pixels to canvas pixels: target = canvas x scale. Example: a 1920 x 1080 canvas drawn into a 3840 x 2160 target passes `SetScreenSize(1920, 1080)` and `SetFramebufferScale(2, 2)`. `1, 1` when the canvas is the framebuffer; set it back to `1, 1` after `Render` if later draws in the frame are 1:1. The Vulkan font backend does not take its size from the renderer, so call its `SetScreenSize` too; left unset it falls back to the swapchain extent and then multiplies by the scale, which is wrong whenever the canvas differs from the swapchain. The GL font backend has no `SetScreenSize`: it takes the canvas size from the font set (`UIFontSet::SetScreenSizeAll`, which `Render` calls with the renderer's size), uses the host's `glViewport`, and scales only its scissor by `SetFramebufferScale`. The default canvas is 1920 x 1080 until `SetCanvasSize` is called. The `UIRetainedHost::canvas` has the same default. At a scale other than 1, bake the fonts for that scale: see "Text quality and UI scale".
3. An input sample: `UIInput_SetSampler(sampler)` with `UIInputSample (*)(bool asOpenGLCoords)`. Fill `x`, `y` (client pixels), `clientWidth`, `clientHeight`, `leftDown`, `rightDown`, `middleDown`, `wheelAccum` (a running counter), `focused`, `keyMods` (`UIPlatformWin32_KeyMods()` on Windows), `timeSeconds`, and `leftPresses`, `rightPresses`, `middlePresses`: counters you raise at every press event, without which a press and release between two frames (a tap, or any click while a frame takes long) is lost. Without a sampler every frame reads as an empty sample.
4. Text and key events, from the window: `UITextInputEvents::PushChar(utf16CodeUnit)` for characters and `PushEditKey(vk, modifiers)` for edit keys (numbers are Win32 virtual-key values); `UINavigationEvents::Push(UINavigationKey)` for navigation keys and `UINavigationEvents::SetHeld(keys)` for keys currently held (`UINavigationWin32::TryMapVirtualKey` maps a virtual key to a `UINavigationKey`). The queues are drained by `UIInputState::BeginFrame`.
5. Textures. The module ships a loader for each renderer (below); `UIAtlas_SetTextureBackend(UITextureGL_Backend())` or `UIAtlas_SetTextureBackend(UITextureVK_Backend(ctx))` before the first `UIAtlas_Register`, and `UIAtlas_ShutdownAll()` before the graphics device goes away. A host may instead install its own `UITextureBackend` (`Load`, `Destroy`, `FlippedV`) with `UIAtlas_SetTextureBackend(&backend)`. `UITextureId` is what the renderer hands to the GPU: on OpenGL the texture name, on Vulkan `(uintptr_t)const VkTexture*`. `FlippedV()` must say whether row 0 of the loaded image is at v = 1 (true for the usual OpenGL upload with a vertical flip; false for Vulkan with no flip); the atlas cache flips the region V values to match (see `LESSONS.md`). Colour textures are sRGB.
6. Themes: `RegisterAllScreenThemes()` once, then `SetActiveScreenTheme(name)`. Three themes ship: `default`, `windows-light`, `windows-dark`. A program with its own themes calls `RegisterScreenTheme(name, factory)` first, or loads skin files (`core\ui_skin_file.h`: `UISkin_LoadFolder(folder)` registers every `*.skin.json` in a folder as a theme by name, with a base skin, atlases relative to the file, `UISkin_SaveFile` and `UISkin_ReloadChanged`; install the texture backend first or call `UISkin_RegisterPendingAtlases()` afterwards, see the header). The active theme is `g_screenTheme`, with its colours mirrored in `g_uiTheme` (both defined by the module); bind widgets to `g_uiTheme`.
7. Retained `ConfirmDialog` and other retained code that needs a draw list, an input state and fonts: `UIRetainedHost_Set({ &drawList, &input, &fonts, Vec2(w, h) })` once, and again whenever the canvas size changes (the dialog lays out from the size it was given). Before that call the retained dialog does nothing.

**OpenGL**

- A header named `gui_gl_loader.h` on the include path, which includes the program's OpenGL loader (a generated one from `glgen`, glew, glad). The module ships none; the GL files include it and need OpenGL 4.5 functions (DSA, persistent mapping). `example\` holds one generated by `glgen` (`glgen.json` there).
- An sRGB-capable default framebuffer and `glEnable(GL_FRAMEBUFFER_SRGB)` before `Render`. The renderers neither request nor enable it; colours are linear (see "Conventions"), and without it the same frame comes out far too dark (the example's clear colour read 3, 4, 7 instead of 29, 34, 47). With WGL that means `WGL_FRAMEBUFFER_SRGB_CAPABLE_ARB` in the pixel format attributes (some drivers list only the `WGL_EXT_framebuffer_sRGB` name, which has the same attribute value). Reading the back buffer for a screenshot is done with `GL_FRAMEBUFFER_SRGB` off, so the bytes are the stored ones. On Linux the `window` module's `LinuxGlRequest` has no sRGB field, so the program cannot ask: it asks the context what it got (`glGetFramebufferAttachmentParameteriv(GL_FRAMEBUFFER, GL_BACK_LEFT, GL_FRAMEBUFFER_ATTACHMENT_COLOR_ENCODING, ...)` is `GL_SRGB` or `GL_LINEAR`). Under Mesa llvmpipe the default framebuffer came back sRGB on GLX and on EGL and the picture matched the Windows one; other drivers are untried.
- The module's GL shaders are all `#version 450 core` (`ui_renderer_gl.cpp`, `winfont_backend_gl.cpp`), so a 4.5 core context is enough, and a compatibility context works too. (Until 2026-12-14 four of the six said `#version 450 compatibility`, which Mesa rejects in a core context; see "What has been tested, and what has not" for what has run since the change.)
- `glViewport(0, 0, targetW, targetH)` with the REAL size of the target in pixels, before `Render`. The renderer never sets the viewport; only its scissors are derived (canvas size times the framebuffer scale). With the 3840 x 2160 example of item 2 (a 1920 x 1080 canvas), that is `glViewport(0, 0, 3840, 2160)`, `SetScreenSize(1920, 1080)` and `SetFramebufferScale(2, 2)`; a viewport left at the canvas size draws the UI into a quarter of the target.
- `winfont::GLFontBackend::OnFrameBegin()` once per frame, before any text is drawn, and `renderer.SetScreenSize(canvasW, canvasH)` (canvas size, see item 2). Start-up: `fontBackend.Init()` and `renderer.Init()` with the context current, then the font set. Shutdown while the context is still current: `UIAtlas_ShutdownAll()`, `UIFontSet::Destroy()`, `renderer.Shutdown()`, `fontBackend.Shutdown()`.

**Vulkan**

- A `vk_core` context. `UIRendererVK::Init(ctx)` and `VulkanFontBackend::Init(ctx)` after `VK_Init`.
- Once per frame, after `VK_BeginFrame` and before the first `Render`: `renderer.SetFrameContext(ctx, f.cmd, f.imageIndex, f.frameIndex)`, `fontBackend.SetFrameContext(...)` with the same values, then `renderer.SetScreenSize(canvasW, canvasH)` and `fontBackend.SetScreenSize(canvasW, canvasH)` (the canvas size, not the swapchain size; see item 2). Without the frame context `Render` does nothing. Call `SetFrameContext` exactly once per frame, before the first `Render`: both functions reset the frame slot's vertex write heads, so a second call after a `Render` makes the next draws overwrite vertices the earlier draws still read. Several `Render` calls in one frame (several draw lists) are fine after one `SetFrameContext`. `SetFrameContext` with a null command buffer drops the cached context and touches no frame slot; a host may call it between frames so nothing records into a submitted command buffer.
- A screen pass open when `Render` is called (`VK_BeginScreenPass` or `VK_EnsureScreenPass`): the renderer draws into the open pass and never opens or ends one. Its pipelines come from `vk_pipeline_variants` per target format (SDR and HDR scene format are both built).
- Start-up: `fontBackend.Init(ctx)` (baking a font creates its atlas through it), `renderer.Init(ctx)`, then the font set. Shutdown: `UIAtlas_ShutdownAll()`, `UIFontSet::Destroy()` (the fonts' atlases), `renderer.Shutdown(ctx)`, `fontBackend.Shutdown(ctx)`, then `VK_Shutdown`.

- Input latency. With `vk_core`'s default present policy (`VkPresentPref::Strict` with `vsync`, which gives FIFO) the display paces the loop and finished frames wait in a queue, so the UI trails the mouse by the frames queued: a dragged slider visibly lags the cursor. Ask for `VkInitInfo::presentPref = VkPresentPref::LowLatency` (MAILBOX where the surface offers it; keep `vsync = true`), and run a frame limiter while `VK_NeedsFrameLimiter(ctx)` is true, asked every frame (such a mode never blocks, so without a limiter the loop renders thousands of frames a second; with FIFO run none, never two pacers: `vk_core\LESSONS.md` item 16). The module itself does not pace frames. `example\hello_vk.cpp` and `example\hello_frame_limiter.h` do this; see `example\README.md`, "Presentation and frame pacing".

**Textures** (optional: the module's own loaders)

- `UITextureGL_Backend()` (`backends\ui_texture_gl.h`) and `UITextureVK_Backend(VkContext& ctx)` (`backends\ui_texture_vk.h`) each return a `UITextureBackend*` that the module owns (one object per process; do not delete it). Install it with `UIAtlas_SetTextureBackend(...)`.
- `Load` decodes the PNG with `png_loader` to RGBA8 whatever the file's layout (grey, grey+alpha, palette, RGB, 16-bit, `tRNS`; this module's test covers grey and grey+alpha, the two layouts the `png_loader` encoder can write, and the others rest on `png_loader`'s own tests), and uploads it as an sRGB texture with clamp-to-edge. The two backends differ on purpose. OpenGL: one level, no mips, `GL_LINEAR` (or `GL_NEAREST` when `nearest` is true); the OpenGL loader matches how UI atlases have always been sampled on OpenGL in the program this module came from, where smooth atlases are not mipmapped. Vulkan: a full mip chain and linear filtering, or one level and point filtering when `nearest` is true. When a file cannot be decoded or uploaded `Load` returns false and logs one line with the file name and the reason. The path is opened as `png_loader` opens a narrow path.
- Handle and row order, fixed by the renderers: on OpenGL the `UITextureId` is the GL texture name, the bottom image row is uploaded first (image row 0 at v = 1) and `FlippedV()` is true. On Vulkan it is `(uintptr_t)const VkTexture*`, the top row is uploaded first and `FlippedV()` is false. The Vulkan backend keeps each `VkTexture` in its own allocation so the address stays put while the id is in use. `ui_texture_rows.h` holds the decode and row-order helpers both backends call, so the tests can run them without a GPU.
- Vulkan `Destroy` goes through `VK_DestroyTexture`, which is deferred (image, view and sampler are freed once the frame slot that may sample them has finished, with no wait for the device). Do not destroy a texture before a draw list that uses it has been rendered.
- Lifetime. The OpenGL backend needs the host's GL context current for `Load` and `Destroy`; call `UIAtlas_ShutdownAll()` while it is still current, before the context is destroyed. The Vulkan backend keeps a reference to the `ctx` it was given, so `ctx` must outlive its textures; call `UIAtlas_ShutdownAll()` before `VK_Shutdown`. Asking `UITextureVK_Backend` for another context while textures of the first are alive is refused and logged.

**Windows**

- `UIPlatformWin32_Install(hwnd, gameCursor)` once, `UIPlatformWin32_Shutdown()` at exit. The cursor shape the UI wants is chosen per frame; the host forwards `WM_SETCURSOR` for the client area: `SetCursor(UIPlatformWin32_Cursor(gameCursor))` and return `TRUE`. Without it the cursor never changes shape (text beam, resize, move). A program that uses the `window` module needs no window procedure of its own for this: an `IWin32MessageHook` installed with `Win32Window_SetMessageHook` (`window\win32\win32_private.h`) sees `WM_SETCURSOR` first (`example\hello_win32.cpp`).
- Clipboard and double-click time come from the same backend. Without `UIPlatformWin32_Install` (and on a platform with no backend, as intended on Linux) `UIPlatform` is an in-memory default: copy and paste work inside the program only, no cursor change, a fixed double-click time. A different platform layer can implement `UIPlatform` and pass it to `UIPlatform_Set`.

**Linux**

- `UIPlatformLinux_Install(setCursor, getClipboard, setClipboard)` (`backends\ui_platform_linux.h`) once. `setCursor` is your function that shows a `UIMouseCursor`; the shared `window` module's `SetCursorShape` is made for it (`example\hello_linux.cpp` has the mapping), without one the cursor never changes. It installs the portable `UIPlatform` and REPLACES any platform installed before it, so call it first, or not at all when the host installs its own `UIPlatform`; calling it again resets the platform and drops anything installed in between. The platform is: an in-memory clipboard (copy and paste work inside the program only), no cursor change and a 0.5 second double-click time. The system clipboard and the cursor shapes are not available, because the shared `window` module has no calls for them yet. The file includes no OS header and also compiles on Windows.
- Linking with the `window` module's Wayland backend: `native_window` compiles its own copy of `stb_truetype.h` with its functions at external linkage, and `winfont_gl4_impl.cpp` here defines the same `stbtt_*` names, so the link fails with `multiple definition of stbtt_...`. Compile `native_window`'s one file with `STBTT_STATIC` (stb's switch for internal linkage); a host that builds through CMake can set `target_compile_definitions(native_window_core PRIVATE STBTT_STATIC)` from outside, as `example\CMakeLists.txt` does. Setting it on this module's side does not work (`winfont.h` calls stb from inline code in every file that includes it).
- Modifier keys on Linux: the `window` module has no `GetKeyState`; keep a held-key table from `OnKeyDown` / `OnKeyUp` and fill `UIInputSample::keyMods` from it (`UI_KEYMOD_SHIFT`, `UI_KEYMOD_CTRL`, `UI_KEYMOD_ALT` from `ui_key_mods.h`), as `example\hello_linux.cpp` does.

**With the `input` module** (optional): `UIInputMapperAdapter_Install(&mapper)` once and `UIInputMapperAdapter_Fill(input)` each frame right after `input.BeginFrame(...)`. It copies the actions `ui_left`, `ui_right`, `ui_up`, `ui_down`, `ui_next`, `ui_prev`, `ui_accept` and `ui_back` (pressed and held) into `input.actionNav`, and routes text-field navigation suppression to `InputMapper::SetSuppressed`, which stops the mapper's KEYBOARD bindings from its next update (gamepad bindings keep working). Register those eight actions in your mapper. Without the adapter, raw keys pushed through `UINavigationEvents` still navigate (arrows, Tab, Enter, Escape); gamepads and rebinding are what you lose, and widgets that read only the action fields (`UIFocusGroup`, the modal helper in `ui_modal.h`) do not respond to the keyboard. A host that fills `actionNav` itself (without the adapter) must check `UIInput_NavSuppressed()` and leave keyboard-origin actions out while it is set, or arrow keys typed in a text field will move a focus group.

## A minimal frame loop

#### Coming from Dear ImGui

`UIContext` is used the same way (widgets in a loop, the values stay yours), with ids from labels, `##` and `PushId`. What is called differently:

| Dear ImGui | `UIContext` |
|---|---|
| `TextUnformatted`, `Text("%d", n)` | `Text(str)`: plain text, you format it. `TextDisabled`, `TextColored`, `TextWrapped` (with an optional wrap width instead of `PushTextWrapPos`) likewise |
| `BeginDisabled` / `EndDisabled` | the same; `MenuItem(label, shortcut, checked, enabled)` and `BeginMenu(label, enabled)` |
| `IsItemHovered` + `SetTooltip` | `SetItemTooltip(text)` (also on a disabled widget) |
| `IsItemActive`, `IsItemActivated`, `IsItemDeactivated`, `IsItemDeactivatedAfterEdit`, `IsItemFocused`, `IsAnyItemActive` | the same |
| `IsMouseDoubleClicked` on an item | `IsItemDoubleClicked()` |
| `InputTextWithHint`, `EnterReturnsTrue` | `InputTextWithHint(label, hint, std::string&)`, then `IsItemSubmitted()` |
| `Selectable("##x")` + `AddText` for a file name | `SelectableText(id, text, selected)` |
| `BeginTable`, `TableSetupColumn`, `TableHeadersRow`, `TableNextRow`, `TableNextColumn`, `EndTable` | `BeginTable(id, columns, flags)`, `TableColumn`, `TableHeaderRow`, `TableNextRow`, `TableNextColumn`, `EndTable` |
| `BeginMainMenuBar`, `GetMainViewport()->WorkPos` / `WorkSize` | `BeginMainMenuBar`, `WorkArea()` |
| `Begin(name, &open)` | `BeginWindow(name, rect, flags, open)`; only while `open` is true |
| `SetItemDefaultFocus`, `SetKeyboardFocusHere`, `SetScrollHereY` | `SetItemDefaultFocus()`, `FocusNextItem()` before the widget, `ScrollToItem()` after it |
| `OpenPopup` at the mouse, `BeginPopupContextItem` | `OpenPopupAtPointer(id)`; `BeginPopupContextItem` opens below the widget |
| clipped text, `RenderTextEllipsis` | `TextShortened(text, width, part)` and `ShortenText`; rows and table headers shorten by themselves |
| id conflict highlight | logged once per name; `DuplicateIds()`, `MarkDuplicateIds(true)` |
| `GetContentRegionAvail`, `Dummy`, `SeparatorText` | `ContentAvailable`, `Dummy`, `SeparatorText` |
| `io.WantCaptureMouse`, `io.WantTextInput`, `IsPopupOpen(any)` | `WantsPointer()`, `UITextInputEvents::AnyFocused()`, `PopupCount() > 0`. (Not `HasTextFocus()`: it only knows the fields already submitted in this frame, so it says no at the top of a frame) |
| `Shortcut`, `IsKeyPressed` for shortcuts | `Shortcut("Ctrl+O")`, after `UIKeyEvents::Push(key, mods, repeat)` in your key event. It is silent while typing or while a menu is open, and an arrow used as a shortcut does not move the focus |
| `PushItemFlag(ButtonRepeat)` | `RepeatButton(label)` |
| `InputText` flags (read-only, password, decimal) | `InputText(label, text, UIField_...)` |
| `SetNextWindowBgAlpha`, `NoInputs`, always on top | `SetNextWindowOpacity`, `UIWindow_NoInput`, `UIWindow_OnTop` |
| table sorting, `ScrollY` with a frozen header, `SpanAllColumns`, clipper | `TableHeaderRow(column, descending)`, `BeginTable(..., height)`, `TableRowSelectable`, `TableClipRows` |
| `DragInt(..., min, max, "%+d ms")`, `SliderFloat(..., "")` | the same; typed numbers are kept to the limits too |
| `PushStyleColor`, `PushStyleVar` | none: the look belongs to the skin |
| `GetBackgroundDrawList` | `DrawList()` before the first window, at `UIDrawLayer::Background` |

Not there: docking, several OS windows, hiding and reordering table columns.

#### Text quality and UI scale

`UIFontQuality` (`font\winfont.h`) says how a font set is baked and drawn. Its defaults are the tuned look for UI text drawn at the screen's own resolution: supersample 1, oversample 3, pixel snap off, kerning on. A bare `winfont::Font` keeps older defaults (2, 2, snap on, kerning off), so a program that never calls `SetQualityAll` does not get the tuned look.

`UIFontQuality::scale` is the number of real screen pixels per UI pixel, any fraction. Glyphs are rasterised at font size x scale, so they reach the screen 1:1; widths, heights and layout stay in UI pixels and do not change. To follow the monitor:

- `scale` = the monitor's DPI scale (`WindowState::dpiScale` in the window module) times any zoom of your own; canvas = client size / scale; `SetFramebufferScale(client / canvas)` on the renderer and the font backend; projection `ortho(0, clientW / scale, clientH / scale, 0, -1, 1)`, not rounded.
- Set `UIFontQuality::scale` to that scale times `g_uiTheme.textScale` (widgets draw their text at the skin's `text.scale`).
- `SetQualityAll(q)` before the first bake; when the scale changes, `RebakeAll(q)` between frames (four fonts, four new atlases; the handles stay valid). While a window is dragged with a fitted scale, wait until the size rests.
- The window module takes sizes in real pixels: multiply your first window size by the DPI scale.

A window squeezed by a small canvas gets its own rectangle back when the canvas grows again. Call `SetSmoothShapes(true)` on the renderer once after `Init`: circles, rounded corners and slanted lines get smooth edges, and straight borders and thin lines a whole number of real pixels, at least one, at every scale. It is off by default; without it a one pixel border is 1 or 2 real pixels wide at 125% or 150% depending on where it falls, and may vanish below 100%. The `View` window of `hello_gui` has all of this as choices (`example\hello_demo.cpp`, `UpdateScale`).

#### Characters beyond plain English

Strings are UTF-8. The font's plain ASCII characters are baked at start; every other character (accents, Greek, Cyrillic, Japanese, symbols) is rasterised the first time it is measured or drawn, at the same quality and scale, with nothing to call. When the font has no such character the fallback fonts are asked in order: `winfont::AddSystemFallbackFonts()` once at start-up adds the usual Windows or Linux ones, `winfont::AddFallbackFont(path)` adds your own (first, to prefer it). A fallback file is read only when a character needs it. A character no font has, and a byte that is not UTF-8, is shown as a replacement character or `?`.

Not done: shaping. Arabic and Hebrew are not reordered, Arabic letters are not joined, Indic scripts are not combined, and emoji have no colour. A line without spaces (Japanese) wraps between characters only where the line is full.

The sketch compiles: `tests\readme_example.cpp` holds it verbatim and `tests\build_and_run.bat` compiles it against the headers.

```cpp
#include "MathUtils.h"
#include "rect2d.h"
#include "screen_theme.h"
#include "ui_atlas_cache.h"
#include "ui_context.h"
#include "ui_input.h"
#include "ui_platform.h"
#include "ui_renderer_gl.h"
#include "ui_renderer_vk.h"
#include "winfont.h"
#include "winfont_backend_gl.h"
#include "winfont_backend_vk.h"
#include "winfont_textbox.h"

// The host fills one input sample per frame: pointer in client pixels, buttons,
// wheel counter, client size, modifier bits, a clock in seconds.
static UIInputSample g_sample;
static UIInputSample SampleInput(bool /*asOpenGLCoords*/) { return g_sample; }

struct Gui
{
    UIInputState input;
    UIContext    ui;
    UIFontSet    fonts;
    GameTextStyles styles;
    bool         checked = false;
};

// Steps shared by both backends. The font backend is created, Init'ed and made
// winfont's default backend by the caller first (winfont::UseVK or UseGL),
// because baking a font creates its atlas through that default backend.
static bool GuiInit(Gui& g, const char* ttf)
{
    RegisterAllScreenThemes();                 // default, windows-light, windows-dark
    SetActiveScreenTheme("windows-dark");      // fills g_screenTheme and g_uiTheme
    UIInput_SetSampler(SampleInput);           // the host's input sample

    g.fonts.CreateAll();                       // the fonts use winfont's default backend (or call SetBackendAll(&backend) here)
    g.fonts.SetYDownAll(true);                 // the UI canvas is Y-down
    g.fonts.SetQualityAll(UIFontQuality());    // the tuned text look; without it fonts keep winfont's older defaults
    if (!g.fonts.InitUI(18, ttf) || !g.fonts.InitHUD(16, ttf) ||
        !g.fonts.InitTitle(30, ttf) || !g.fonts.InitDebug(14, ttf))
        return false;
    g.styles.ResetDefaults();

    g.ui.Bind(g.input, g_uiTheme, g.fonts);
    g.ui.SetLayoutPath("ui_layout.json");      // window positions are saved here
    return true;
}

// One frame of widgets; the same for both backends. canvasW and canvasH are the
// canvas size in UI pixels (also given to SetCanvasSize and BeginFrame).
static void GuiBuild(Gui& g, int canvasW, int canvasH, float dt)
{
    g.input.BeginFrame(false, canvasW, canvasH);           // reads the sampler; maps client pixels to canvasW x canvasH
    // With the input module: UIInputMapperAdapter_Fill(g.input);
    g.ui.SetCanvasSize(Vec2((float)canvasW, (float)canvasH));
    g.ui.Begin(dt);
    if (g.ui.BeginWindow("Hello", Rect2D(40.f, 40.f, 320.f, 200.f), UIWindow_Movable))
    {
        g.ui.Label("Hello from gui");
        g.ui.Checkbox("Enabled", g.checked);
        if (g.ui.Button("Quit")) { /* the host's quit request */ }
    }
    g.ui.EndWindow();
    g.ui.End();
}

// Vulkan, once per frame: after VK_BeginFrame (f is its VkFrame), before the first
// Render of the frame. Call it exactly once; a second call after a Render resets the
// vertex write heads and the next draws overwrite vertices the first ones still read.
static void GuiBeginFrameVk(UIRendererVK& renderer, winfont::VulkanFontBackend& fontBackend,
                            VkContext& ctx, const VkFrame& f, int canvasW, int canvasH)
{
    renderer.SetFrameContext(ctx, f.cmd, f.imageIndex, f.frameIndex);
    fontBackend.SetFrameContext(ctx, f.cmd, f.imageIndex, f.frameIndex);
    renderer.SetScreenSize(canvasW, canvasH);              // the canvas size in UI pixels, not the swapchain size
    fontBackend.SetScreenSize(canvasW, canvasH);           // the canvas size again; not taken from the renderer
}

// Vulkan, once per draw list, with the screen pass open (VK_BeginScreenPass or
// VK_EnsureScreenPass). sx and sy are framebuffer pixels per canvas pixel.
static void GuiDrawVk(Gui& g, UIRendererVK& renderer, winfont::VulkanFontBackend& fontBackend,
                      int canvasW, int canvasH, float sx, float sy, float dt)
{
    renderer.SetFramebufferScale(sx, sy);
    fontBackend.SetFramebufferScale(sx, sy);
    GuiBuild(g, canvasW, canvasH, dt);
    renderer.Render(g.ui.DrawList(), g.fonts, g.styles,
                    aae::math::ortho(0.f, (float)canvasW, (float)canvasH, 0.f, -1.f, 1.f));
    renderer.SetFramebufferScale(1.f, 1.f);    // back to 1:1 for later draws in the frame
    fontBackend.SetFramebufferScale(1.f, 1.f);
}

// OpenGL, once per frame, before the first draw.
static void GuiBeginFrameGl(UIRendererGL& renderer, winfont::GLFontBackend& fontBackend, int canvasW, int canvasH)
{
    fontBackend.OnFrameBegin();                // resets the font vertex buffer tail
    renderer.SetScreenSize(canvasW, canvasH);
}

// OpenGL, once per draw list, with the host's context current.
static void GuiDrawGl(Gui& g, UIRendererGL& renderer, winfont::GLFontBackend& fontBackend,
                      int canvasW, int canvasH, float sx, float sy, float dt)
{
    renderer.SetFramebufferScale(sx, sy);
    fontBackend.SetFramebufferScale(sx, sy);
    GuiBuild(g, canvasW, canvasH, dt);
    renderer.Render(g.ui.DrawList(), g.fonts, g.styles,
                    aae::math::ortho(0.f, (float)canvasW, (float)canvasH, 0.f, -1.f, 1.f));
    renderer.SetFramebufferScale(1.f, 1.f);
    fontBackend.SetFramebufferScale(1.f, 1.f);
}

// Start-up and shutdown order, Vulkan: font backend (UseVK), renderer Init, GuiInit;
// shutdown is the reverse (UIAtlas_ShutdownAll first, then fonts.Destroy(),
// renderer.Shutdown(ctx), fontBackend.Shutdown(ctx), winfont::Shutdown(), VK_Shutdown).
// winfont's default-backend slot owns the font backend UseVK / UseGL made.
static bool StartVk(Gui& g, UIRendererVK& renderer, winfont::VulkanFontBackend*& fontBackend,
                    VkContext& ctx, const char* ttf)
{
    fontBackend = winfont::UseVK(ctx);
    return fontBackend && renderer.Init(ctx) && GuiInit(g, ttf);
}

static bool StartGl(Gui& g, UIRendererGL& renderer, winfont::GLFontBackend*& fontBackend, const char* ttf)
{
    fontBackend = winfont::UseGL();
    return fontBackend && renderer.Init() && GuiInit(g, ttf);
}

static void StopVk(Gui& g, UIRendererVK& renderer, winfont::VulkanFontBackend& fontBackend, VkContext& ctx)
{
    UIAtlas_ShutdownAll();
    g.fonts.Destroy();
    renderer.Shutdown(ctx);
    fontBackend.Shutdown(ctx);
    winfont::Shutdown();                       // deletes the backend UseVK made; fontBackend is dangling now
}

static void StopGl(Gui& g, UIRendererGL& renderer, winfont::GLFontBackend& fontBackend)
{
    UIAtlas_ShutdownAll();
    g.fonts.Destroy();
    renderer.Shutdown();
    fontBackend.Shutdown();
    winfont::Shutdown();                       // deletes the backend UseGL made; fontBackend is dangling now
}
```

The OpenGL frame needs the host's `gui_gl_loader.h`; the compile test supplies a stand-in. A window opened with the `window` module, a `vk_core` frame (`VK_BeginFrame`, `VK_BeginScreenPass`, ..., `VK_EndScreenPass`, `VK_EndFrame`) and the forwarding of window events to the functions in the previous section complete a program; the `vk_core` README has the frame loop.

## Skins

A skin is the look of a program's interface in one text file: colours, sizes, spacings and, if you want, pictures for buttons, panels, sliders and the rest. A program loads skin files by name, and the user can switch between them. There is no code to write per skin and no recompile: change the file, press a key, see the change (colours and sizes at once; edited art too, see "Reloading while the program runs").

This section is written for someone who has never seen the code and wants to reskin a program that uses `gui`.

### The smallest useful skin

Make a file called `mine.skin.json`:

```json
{
  "skin": 1,
  "name": "mine",
  "style": {
    "button.normalFill": "#2060A0",
    "row.height": 34
  }
}
```

That is a complete skin. It says: version 1 of the format, called `mine`, and two changes to the default look: blue buttons and taller rows. Everything it does not mention stays as the base skin has it (the base is `default` unless the file says `"base"`).

Comments (`// ...` and `/* ... */`) are allowed in skin files.

### What the program does to use it

```cpp
#include "ui_skin_file.h"
#include "screen_theme.h"

RegisterAllScreenThemes();                    // the three built-in themes
UIAtlas_SetTextureBackend(UITextureGL_Backend());   // or UITextureVK_Backend(ctx); first, if any skin has pictures (see "Start-up order")
UISkinMessages messages;
int loaded = UISkin_LoadFolder("skins", &messages);   // every *.skin.json in the folder
SetActiveScreenTheme("mine");                 // switch to it by name
```

`UISkin_LoadFile(path, &messages)` loads one file. A loaded skin is an ordinary theme: `SetActiveScreenTheme(name)` and `MakeScreenThemeByName(name)` find it like the built-in ones. `messages` is optional; every message is also written to the log. Each `UISkinMessage` has `error` (false for a warning), `file`, `field` (when there is one) and `text`.

To try changes quickly, call `UISkin_ReloadChanged()` now and then (once a frame is fine, or when a key is pressed: the example uses F5). It looks at the modification time of every loaded skin file and of the image and regions file of every registered atlas, re-reads what changed, rebuilds the skins that are based on a reloaded one and, if the active skin is among them, applies it again. It returns how many skins it reloaded. It does not run a watcher thread; the program decides when to ask. See "Reloading while the program runs" for what it picks up and what it does not.

All the strings of this API are UTF-8, and a skin file or folder with any Unicode name loads on Windows whatever the code page (a name the narrow code page cannot hold used to be the one way to make the loader throw; a bad entry now gives one message and the other files still load). The one thing that still assumes plain ASCII on Windows is the atlas: the image and regions paths are handed as plain strings to `UIAtlas_Register` and the texture loader, which read them in the system's narrow encoding. Keep the atlas file names, and the folder they sit in, ASCII on Windows. On Linux this does not matter.

### The format

```json
{
  "skin": 1,
  "name": "kenney",
  "base": "default",
  "atlases": [
    { "name": "kenney_ui", "image": "art/ui.png", "regions": "art/ui.json", "filter": "linear" }
  ],
  "style": {
    "button.skin.enabled": true,
    "button.skin.atlas": "kenney_ui",
    "button.skin.region": "button_normal",
    "button.skin.nineSlice": true,
    "button.normalText": "#FFFFFF",
    "row.height": 34
  }
}
```

- `skin`: the format version. It must be `1`.
- `name`: required. The name the skin registers under. A skin may not take the name of a built-in theme (`default`, `windows-light`, `windows-dark`) or of a skin already loaded from another file.
- `base`: optional, default `"default"`. The skin it starts from; only what differs from it is written. It can be a built-in theme or another skin file (in `UISkin_LoadFolder`, bases load before the skins that name them, whatever the order of the files). A base that does not exist, a skin that names itself and a cycle of bases are errors.
- `atlases`: optional. The picture files the skin uses, each with a `name` (the name the `style` entries use), an `image` (PNG), a `regions` file (see "Adding pictures") and a `filter`: `"linear"` (smooth, the default) or `"nearest"` (hard pixels, for pixel art). `image` and `regions` are paths relative to the folder of the skin file, and they must be relative: a path with a drive letter or a `:`, a leading slash or backslash (absolute paths and UNC paths such as `\\host\share\a.png` or `//host/share/a.png`) or a device name (`CON`, `NUL`, `COM1`, ...) is an error that names the field and the file, so a skin file from somewhere else cannot make the program open an arbitrary file or reach another computer. `..` is allowed (the example's skins name `../hello_atlas.png`), but for a skin you want to copy or hand to someone as a folder, keep its atlas files inside the skin's own folder (`art/ui.png` as above, not `../ui.png`): a skin that reaches out of its folder loses its art, with a warning, when the folder is copied alone. Atlas names are global to the program: see "Atlas names are global". The file must be at most 4 MB and its JSON at most 8 levels deep (the format needs 3); a larger or deeper file is an error that says so and nothing is read.
- `style`: the changes, as named fields (the full list is at the end of this section). An unknown name, a wrong type or a number outside its range is an error.

Any other key at the top level is an error too, which catches typing `"styles"` for `"style"`.

### How colours are written

A colour is `"#RRGGBB"` or `"#RRGGBBAA"` (hexadecimal, as in any picture program or web page, upper or lower case; `AA` is the opacity, `FF` is solid), or four numbers `[r, g, b, a]` between 0 and 1. The hexadecimal form and the first three numbers are sRGB, the colours you see in a colour picker, so `"#808080"` looks like a middle grey. The alpha is plain opacity. Write colours the way you would pick them; the module converts them for drawing (colours are linear inside the renderers, see "Conventions").

A skin written by a program (`UISkin_SaveFile`, the style editor's "Save as skin") uses the four-number form, because 8 bits per channel cannot hold every colour a program can have. Write hexadecimal by hand.

### Adding pictures

A skin can draw buttons, panels, sliders, check boxes, tabs and other parts from pictures instead of plain colours. Each part is a skin slot; the slot names are the prefixes of the fields: `button.skin`, `panel.skin`, `slider.trackSkin`, `slider.thumbSkin`, `checkbox.frameSkin`, `checkbox.checkSkin`, `radio.frameSkin`, `radio.dotSkin`, `tabs.headSkin`, `tabs.pageSkin`, `dropdown.skin`, `scrollbar.trackSkin`, `scrollbar.thumbSkin`, `tooltip.skin`, `textField.skin`, and three for windows made with `UIContext` (see "Art on windows" below): `window.skin`, `window.titleSkin` and `popup.skin`.

1. Draw all the pictures of the skin into one PNG file, the atlas, with some space between them.
2. Write a regions file next to it that gives each picture a name and a rectangle. The format is the one Aseprite exports (a program can write it too; `example\make_atlas.py` writes one):

   ```json
   {
     "frames": [
       { "filename": "button_normal",  "frame": { "x": 4,  "y": 4, "w": 64, "h": 32 }, "border": [10, 10, 10, 10] },
       { "filename": "button_hover",   "frame": { "x": 76, "y": 4, "w": 64, "h": 32 }, "border": [10, 10, 10, 10] }
     ],
     "meta": { "size": { "w": 512, "h": 128 } }
   }
   ```

   `filename` is the name of the region, `frame` its rectangle in pixels (`x`, `y` from the top left), `meta.size` the size of the whole PNG. The optional `border` is the nine-slice border described below, left, top, right, bottom, in pixels of the picture.
3. List the atlas in the skin and point a slot at a region:

   ```json
   "atlases": [ { "name": "ui", "image": "ui.png", "regions": "ui.json" } ],
   "style": {
     "button.skin.enabled": true,
     "button.skin.atlas": "ui",
     "button.skin.region": "button_normal",
     "button.skin.nineSlice": true
   }
   ```

4. For different pictures when the pointer is over the widget, or when it is pressed or selected, add `button.skin.hoverRegion`, `button.skin.pressedRegion` and `button.skin.selectedRegion` (the same for every slot). A state without a region of its own uses the base region. The fields `button.skin.brightness`, `.hoverBrightness`, `.pressedBrightness` and `.selectedBrightness` multiply the picture's colour in each state (1 is unchanged); a skin with art for every state sets them all to 1.

The names `ui.png` and `ui.json` above are examples; use any file names.

Working samples are in `example\skins\`: a colour-only skin, a light skin that also changes sizes, and a skin with pictures for buttons, the slider and the check box (`sample-art`, with art in `example\hello_atlas.png`). Run `hello_gui` and pick them in the Skin list; copy one and edit it (see `example\README.md`, "Skins in the example").

### How a picture is stretched: borders, `cornerScale`, `contentInset`

A button is wider or taller than its picture, so the picture must stretch. Stretching a rounded corner makes it ugly, so with `nineSlice` the picture is cut into nine cells by four lines, and each cell stretches only as far as it should:

```
        left border                      right border
            |                                 |
   +--------+---------------------------------+--------+
   |   1    |               2                 |   3    |   top border
   |        |                                 |        |
   +--------+---------------------------------+--------+  <- top line
   |        |                                 |        |
   |   4    |               5                 |   6    |
   |        |                                 |        |
   +--------+---------------------------------+--------+  <- bottom line
   |   7    |               8                 |   9    |   bottom border
   +--------+---------------------------------+--------+
```

The corners (1, 3, 7, 9) are drawn as they are and never stretch. The top and bottom strips (2, 8) stretch sideways only, the left and right strips (4, 6) stretch up and down only, and the middle (5) stretches both ways. If the widget is smaller than the two borders together, the borders shrink to fit.

- `<slot>.border.left`, `.top`, `.right` and `.bottom` are the four border sizes in pixels of the picture. `<slot>.border` sets all four at once. If all four are 0, the borders written in the regions file (`"border"`) are used.
- `<slot>.cornerScale` sets the size the border cells are drawn at. `0` (the default) draws them at their pixel size in the picture, so a picture made for a 64 pixel tall button drawn into a 30 pixel tall one has corners that are too big. Above 0, they are drawn at the border times a scale: `1` means "the picture's own size, shrinking in proportion when the widget is smaller than the picture", `2` means twice that size, and the scale never goes above the number you give. The scale is worked out from the base region's size for every state, so hover and pressed pictures of another size draw the same corners. Use `1` when a skin has to look right on buttons of many heights. The largest value is 4.
- `<slot>.tile` (a bool, default `false`) repeats the picture's centre instead of stretching it; see "Tiling" below.
- `<slot>.contentInset` is read by text fields and by `window.skin` (see "Art on windows"; on every other slot, `popup.skin` and `window.titleSkin` included, the field is accepted and does nothing). For a text field it is the distance from the edge of the field to where the text may start, for art whose frame reaches past the border. `0` means the border plus 4 pixels, worked out like this. When the slot's `cornerScale` is above 0: the border exactly as the picture is drawn, that is the slot's own border if any of its four is set, else the border written in the regions file, times the corner scale of that moment (the same helper does the drawing and this, so they cannot disagree). When `cornerScale` is 0: only the slot's own border counts, at full size; a border that is written only in the regions file gives no inset (screens made before `cornerScale` existed keep their text where it was), so for such art set `<slot>.border` or `<slot>.contentInset`, or use `cornerScale` 1.

#### Setting the borders by dragging them

Counting pixels by hand is slow. The style editor has a border editor for this. In the program, set `UIStyleEditor::Get().skinTools = true` and call `SetSkinFolder(folder)` once, and show the editor as usual (`UIStyleEditor::Get().open = true`, and `Emit(context)` once a frame while it is open; it edits the active theme, so pick the skin with `SetActiveScreenTheme` first). The host must also call `UIStyleEditor::Get().ApplyPending(g_screenTheme, g_uiTheme)` once every frame (`void ApplyPending(ScreenTheme& screen, UITheme& colors)`; a good place is the start of the frame, before the widgets are drawn): the editor and the border editor only change their own copy of the theme, and this call is what copies a pending edit into the live theme, so without it the panel's preview changes and the widgets of the program do not. The example program hosts exactly this behind F6: run `hello_gui`, pick a skin, press F6 for the editor window, press "Skin art" in it, drag the guides and press "Save as skin": the file goes into the example's skins folder, so with nothing to write you can tune the borders of a sample and keep the result (`hello_demo.cpp`, `ToggleStyleEditor`, `Build` show the calls; its test-only `--border-editor` switch draws only the skin art panel, for a picture of it); the module's tests (`tests\ui_inspector_style_test.cpp`, `SkinTools`) drive the same calls in this order. The editor window then has a skin name box, a "Save as skin" button and a "Skin art" button. "Skin art" (or `skinArtOpen = true`) opens a window that does this:

- a drop-down chooses the slot (`button.skin`, `panel.skin`, ...), and another the region of its atlas;
- the region is drawn enlarged by a whole number (as large as fits a 256 by 192 box, at least 1 and at most 8 times, so a region larger than that box overflows it and a tiny one is not enlarged beyond 8) with four red guide lines at the borders;
- drag a guide with the mouse to move that border; the editor moves it by whole pixels of the picture. The four number fields beside the picture set the same borders, and a field that has the focus moves by one pixel with the arrow keys, so the keyboard and a gamepad can do it too. A `cornerScale` field is beside them;
- under the picture, the slot's art is drawn at three sizes, under a "Preview" heading and each with a caption (`small 72 x 28`, `medium 180 x 56`, `wide 320 x 30`), with the borders and `cornerScale` you have set, so you see the result as you drag.

A slot whose `nineSlice` is off says so in the panel ("nineSlice is off: borders do nothing"): the preview always shows the nine-slice, but the program's widgets stretch the picture as a whole until `<slot>.nineSlice` is true. Setting all four borders to 0 does not mean "no border": it means "use the region's own borders from the regions file", so a slot cannot be given zero borders when its region has some. The colour fields of the editor window are linear RGBA (the numbers the renderers use), while skin files hold sRGB: a value copied from a slider into a file gives a darker colour; write colours in the file the way you pick them (`#RRGGBB`) or let "Save as skin" write them.

A slot with no art (no atlas set, an atlas that is not registered, a region that is not in the atlas, or a region with no size or no texture) shows a message instead of a picture. The edits go to the theme being edited. "Save as skin" writes it to `<folder>/<name>.skin.json` and loads it. The name uses letters, digits, `_` and `-`; an empty box means `<skin>-edit`. A skin that came from a file and is saved under its own name goes back to its own file. A loaded skin is never renamed in place: into its own file, a name that differs from the loaded one only by letter case is saved under the loaded name, and any other name is refused with the advice to save to a new file. The same thing is `UIStyleEditor::SaveAsSkin(path, name, baseName, &error, overwrite = false)`, which keeps the atlases of the skin that was edited (their paths are made relative to the new file), and `UISkin_SaveFile` below.

Two things to know about saving:

- A save never replaces another file silently. When the target file exists and is not the file the edited skin was loaded from, "Save as skin" shows a message that the file exists and writes nothing; an "Overwrite" button then appears, and only that second, deliberate press replaces the file (changing the name, or activating another skin, withdraws the offer). `SaveAsSkin` behaves the same: it returns false with the message in `error` and leaves the file untouched, unless the caller passes `overwrite = true`; `WouldOverwrite(path)` asks beforehand. Saving a loaded skin back to its own file needs no second press.
- A save writes the whole file again, in the saver's form. Comments and hexadecimal colours that were written by hand in the old file are gone (colours come back as `[r, g, b, a]` arrays), and so is anything the loader does not read. Keep a copy of a hand-written skin before saving over it.

"Save overrides" in the editor window is a different thing from "Save as skin": it writes the changed fields of the active theme, by theme name, to `ui_theme_overrides.json` (in the current folder unless `SetPath` says otherwise), and every activation of that theme name applies those entries on top of the skin, also in a program that never shows the editor. A skin file you edit later therefore does not show a field that an override entry still sets; delete the entry (or the file) to see the skin's own value. For skins, use "Save as skin".

Edits that have not been saved are lost when the active skin is loaded again. Re-activating a skin sets the editor back to what the skin file holds (plus the "Save overrides" file, if you use it): that happens on `UISkin_ReloadChanged` after the file changed (the F5 reload of the example), on `UISkin_LoadFile` or `UISkin_LoadFolder` of a file that is already loaded, when a skin the active one is based on is reloaded, and on `SetActiveScreenTheme`. Saving under the skin's own name does it too: the file is written first, so what you see afterwards is what you saved. All of this applies when the active theme is that skin or one based on it. Saving under a new name re-activates nothing; the active theme and its edits stay.

### Tiling: `<slot>.tile`

With `nineSlice` and `<slot>.tile` set to `true`, the centre cell (5 in the drawing above) is not stretched: the centre of the picture is repeated at its drawn size (its pixels times the scale the border cells use, which is `1` when `cornerScale` is `0`) over the whole cell, starting at the cell's top-left corner. The last column and the last row are cut off, not squeezed. The top and bottom strips (2, 8) repeat sideways and the left and right strips (4, 6) repeat up and down in the same way; the corners are the same as without tiling. Use it for a textured background such as parchment, wood or a weave: give the picture a border and draw the texture in the middle. Without `nineSlice` (or with all borders 0) `tile` does nothing. The result is the same on OpenGL and Vulkan, the trimmed last row always cuts the bottom of the art.

The repeats are separate rectangles in the draw list, not a texture wrap mode (the art lives in an atlas, where wrap cannot work), and the cost is one rectangle per repeat. A draw that would need more than 65536 rectangles (the centre's repeats plus the four strips' repeats) is drawn stretched instead, and the log says so once for that slot. That is far above any ordinary use: a 16 pixel centre tile on a full 1920 x 1080 window is about 8000 rectangles and tiles. The repeat positions are computed from their index, so neighbouring repeats share an exact coordinate. When a small widget makes the border cells shrink to fit, the repeat size is not shrunk with them, so in a very small rectangle the texture is drawn larger than the border around it.

**Seams.** A repeat shows the centre of the picture. With a linearly filtered atlas, the pixels at the edge of a repeat are blended with the texel just outside the centre whenever the repeat does not land on whole screen pixels (a `cornerScale` other than 1, a window at a fractional position, a different framebuffer scale). What the blend picks up is whatever the picture holds directly outside the centre: the inner row and column of the border. So what keeps the seam out is the art itself:

- the pixels of the picture next to the centre cell must be the pattern continued, the centre's own pixels wrapped around, and the pattern must repeat with the centre's size as its period. Then the blend at an edge mixes the repeat with what the next repeat would show. A frame line, a shadow or any other colour right next to the centre shows as a faint line at every repeat. Put the frame further out in the border;
- register the atlas with nearest filtering (`"filter": "nearest"` in the skin's `atlases` entry) if blending cannot be avoided: nothing is blended, at the price of hard pixel edges when the art is scaled.

The 1 to 2 pixel gutter of repeated edge pixels around a picture in the atlas is another thing and does nothing for repeat seams: it protects the outer edge of the picture (where a neighbouring region in the atlas could be picked up). A repeat drawn much smaller than the art (a `cornerScale` of about 0.5 or less, or a window shorter than the art) is filtered across more than one texel when the texture has mip levels (the Vulkan texture loader builds them), and a faint seam can remain even with continued art.

The example's `art_window` is built that way: `make_art_atlas.py` draws a 32 x 32 weave as the centre, continues the same weave into the inner part of the border (so the border next to the centre is the tile wrapped around), and also leaves the 2 pixel gutter for the picture's outer edge.

### Art on windows: `window.skin`, `window.titleSkin`, `popup.skin`

Windows made with the immediate-mode API (`UIContext::BeginWindow`, popups, modal popups, menus and combo lists) were drawn from the panel colours and ignored `panel.skin`, which is for retained panels (confirm dialogs, boxes, documents) and keeps that meaning. Three slots of their own put art on them. All three are off in every skin that does not set them.

| Slot | What it draws |
| --- | --- |
| `window.skin` | the frame and body of a window (both `BeginWindow` forms), and of a modal popup (`BeginPopupModal`) |
| `window.titleSkin` | the title bar strip: over the top `panel.titleHeight` of a window that has a title bar (of a collapsed window too, which is only that row); for a modal, from the popup's top edge down through its padding and the title row. Drawn on top of the body |
| `popup.skin` | popups that are not modal: menus, combo lists and context popups |

The rules:

- A slot that is not enabled, or whose art cannot be found (unknown atlas or region), draws exactly what is drawn without it. An enabled slot draws its art instead of the colour fill and border of that part. Text, separators, resize grips, scrollbars and the contents are unchanged.
- The window that has the focus, and a modal, use the slot's `selectedRegion` when it is set, else the base region, so a skin can show which window is active.
- `window.skin.contentInset`, when above 0, is added to the window's inner padding on all four sides (and to a modal's padding), so content stays off a thick frame. With 0 the padding is as before.
- `cornerScale`, `border` and `tile` work as for every other slot. `contentInset` does something only on `window.skin`; it does nothing on `window.titleSkin` and `popup.skin`.
- The contents are not clipped to the art's shape: a frame with large rounded corners leaves transparent corner pixels that content can still draw into, which `window.skin.contentInset` is there to prevent.
- Tooltips are not included: they keep `tooltip.skin`. Retained panels keep `panel.skin`, and the retained drop-down keeps `dropdown.skin`.

The example's `skins/sample-art.skin.json` sets all three, with a tiled weave as the window body.

### Making one skin from another

`"base": "other-skin"` starts a skin from another, built-in or from a file, and the file lists only the differences. A dark variant of a picture skin is a file of a few colour lines with the picture skin as its base. The atlases of the base are registered by the base's own file; a skin that uses the same atlas as its base does not need to list it again, and if it does list it, with the same files, nothing happens twice.

### Loading, activating, saving

- `UISkin_LoadFolder(folder, &messages)` loads every `*.skin.json` in the folder (not the folders inside it) and returns how many registered.
- `UISkin_LoadFile(path, &messages)` loads one file. Loading a file that is already loaded reloads it.
- `SetActiveScreenTheme(name)` makes a skin the one the program draws with (`g_screenTheme`, and `g_uiTheme` for the colours).
- `UISkin_ReloadChanged(&messages)` reloads the skin files and atlas files that changed, as above.
- `UISkin_SaveFile(path, theme, baseName, atlases, &error)` writes a theme as a skin file: only the fields that differ from `baseName`, plus the atlases you give (`UISkinAtlasRef`: name, image, regions, nearest). It reads the text back before it writes and refuses, naming the field, a theme the file cannot hold (a number that is not finite or outside its range); then nothing is written. It also refuses an atlas whose `image` or `regions` is not a relative path (another drive, an absolute path): the message says the path cannot be written in a skin file, and nothing is written. Colours are written as the sRGB float that decodes to exactly the theme's value, so a saved skin that is loaded and saved again gives the same bytes, and linear 1 is written as `1`. Numbers are written in the shortest form that reads back (`std::to_chars`), whatever the C locale.
- `UISkin_Info(name, info)` tells where a loaded skin came from: its file, its base and its atlases (absolute paths).

### Reloading while the program runs

`UISkin_ReloadChanged(&messages)` (the example's F5) does this when the program calls it:

- A skin file whose modification time changed is read again. A mistake in it keeps the last good version and is reported once.
- An atlas whose image file or regions file changed (the same paths, new contents or a new time) is registered again: the cache destroys the old texture and regions and loads the new ones (the Vulkan texture loader frees the old image only after the frames in flight are done). Widgets look a region up by name each time they draw, so the next frame shows the new picture and the new `border` values; nothing holds an old id. Every skin that uses the atlas, its own or inherited, counts in the returned number, and the slots are checked again (a region that the new regions file no longer has is a warning naming it). A regions file that is not valid JSON, for example while an editor is half way through writing it, leaves the registered art as it is, gives one warning, and is looked at again when the file changes.
- Not picked up: a change that leaves the modification time as it was. A file system with coarse times (FAT: 2 seconds) can show two quick saves as one change, and the second is missed until the file changes again; save once more. Not picked up either: art after the graphics device or the GL context was created again. `UIAtlas_ShutdownAll()` drops every atlas, and `UISkin_ReloadChanged` only re-registers atlases whose files changed. Call `UISkin_LoadFolder` (or `UISkin_LoadFile`) again after the new device exists: that registers every skin's atlases again.
- Files that are new in the folder are not seen by `UISkin_ReloadChanged`; `UISkin_LoadFolder` finds them (the example's F5 does both).

### Atlas names are global

An atlas name belongs to the whole program: the cache is keyed by the bare name, for every skin and for the program's own `UIAtlas_Register` calls. The rules:

- Two skins may name the same atlas with the same image, regions and filter: it is loaded once (the second skin need not list it at all if it is based on the first).
- Two skins that give one atlas name different files cannot both load. The second one is refused as a whole, with an error that names both skin files and the files of the first: `atlas 'ui' is already registered by <first file> with other files (<image>, <regions>)`. Give your atlas a name nobody else uses, for example your skin's name as a prefix (`mine_ui`).
- A skin whose atlas name was registered by the program itself (not by a skin) loads, but the skin's files for it are not loaded, with a warning.
- If the program calls `UIAtlas_Register` with a name a loaded skin already registered, using other files, the skin's art is replaced and a warning is logged that names both (`UISkin_LastAtlasClash()` holds the text). Nothing else changes.

### Start-up order

Pictures need the program's texture backend (`UIAtlas_SetTextureBackend`). Install it before loading skins. If a skin with atlases loads while no backend is installed, it registers anyway and its atlases wait in a queue, with one warning; the queue is registered by the next `UISkin_LoadFile`, `UISkin_LoadFolder` or `UISkin_ReloadChanged` made with a backend installed, or by `UISkin_RegisterPendingAtlases()`. Art is never dropped silently: it is registered, queued, or named in a warning.

### When something is wrong

- A mistake in a file (invalid JSON, an unknown field, a wrong type, a number out of range, a bad colour, a missing `name`, another `skin` version, an unknown top-level key, a base that cannot be found, a name that is taken): one message that names the file and, where there is one, the field. The skin is not registered and nothing changes; other files still load. If the skin was already loaded, it keeps the values it had.
- Missing art (the image or the regions file does not exist, an atlas that does not load, a region name that is not in the atlas): a warning that names the atlas or the region. The skin still registers and the slot draws its plain colours.
- A mistake introduced while the program runs: `UISkin_ReloadChanged` keeps the last good version, reports the error once, and tries the file again when it changes.
- A reloaded file cannot change the skin's name.

### What a skin cannot change yet

A skin sets the fields of the screen theme (`ScreenTheme`: its colours, sizes and spacings, and the skin slots). It cannot change:

- fonts: the typeface and the pixel sizes belong to the program's `UIFontSet`; only the text scale (`text.scale`) and the text colours are in a skin;
- which widget a skin slot applies to. Slots are theme-wide: `button.skin` applies to every button of the active theme. A program that wants one differently skinned button switches the slot on and off around that button, as the example's start-up look does;
- pictures for a widget's disabled state (a disabled widget uses the picture of its normal state with the disabled text colour), and any state beyond normal, hover, pressed and selected;
- the layout of a program's own screens, and anything that is a widget's behaviour rather than its look.

Pictures reach a skin only through an atlas (a PNG and its regions file). A skin cannot hold picture data itself.

### The field reference

Every value a skin can set has a name. This list is made by the program, so it is always the real one: build `example\hello_gui` and run `hello_gui --skin-fields > fields.txt`, or call `UISkin_FieldReference()`, which returns this text. Each line is the name, the type (`number`, `color`, `bool` or `string`), the range for a number, and the value in the `default` theme. A colour field takes one colour (`button.normalFill`); `button.radius` and `<slot>.border` are shorthands that set several values at once and are not written by `UISkin_SaveFile`. Two names look alike and are different: `slider.thumbCenterInset` and `scrollbar.thumbCenterInset` each shorten the travel of the thumb at both ends of its track by that many pixels, while `scrollbar.thumbInset` is the gap between the scrollbar thumb and the sides of its track (the thumb is narrower than the track by twice that gap).

To make this list again after a field changes: build the example (`example\build.bat`) and run `example\build\hello_gui.exe --skin-fields`; paste the output between the lines of three backticks below, between the two comment markers; `tests\ui_skin_file_test.cpp` compares that block with `UISkin_FieldReference()`, so a list that has gone stale fails the module's tests.

<!-- field-reference-begin -->
```
text.scale  number  0.25..4  default 1
text.color  color  default [0.9639762,0.97314817,0.9911565,1]
text.value  color  default [0.9776915,0.9776915,0.9776915,1]
text.title  color  default [1,1,1,1]
text.disabled  color  default [1,1,1,0.45]
window.titleFill  color  default [0.31330416,0.34919018,0.41002086,0.95]
separator.color  color  default [1,1,1,0.1]
modal.dim  color  default [0,0,0,0.45]
panel.border  number  0..16  default 1
panel.titleHeight  number  16..100  default 42
panel.titleBarBorder  number  0..64  default 1
panel.separatorThickness  number  0..64  default 1
panel.footerHeight  number  0..1000  default 54
panel.sectionHeaderExtraHeight  number  0..1000  default 4
button.border  number  0..16  default 1
button.width  number  0..4000  default 120
button.height  number  0..4000  default 30
button.gap  number  0..1000  default 10
row.height  number  8..200  default 28
row.gap  number  0..100  default 6
row.labelFraction  number  0..4  default 0.58
row.columnGap  number  0..1000  default 14
row.border  number  0..64  default 0
row.highlightInset  number  0..200  default 1
slider.trackHeight  number  0..100  default 0
slider.thumbWidth  number  0..100  default 0
slider.thumbHeight  number  0..100  default 0
slider.thumbCenterInset  number  0..100  default 0
button.padding.left  number  0..200  default 12
button.padding.top  number  0..200  default 6
button.padding.right  number  0..200  default 12
button.padding.bottom  number  0..200  default 6
panel.padding.left  number  0..200  default 12
panel.padding.top  number  0..200  default 12
panel.padding.right  number  0..200  default 12
panel.padding.bottom  number  0..200  default 12
panel.outerPadding.left  number  0..200  default 16
panel.outerPadding.top  number  0..200  default 16
panel.outerPadding.right  number  0..200  default 16
panel.outerPadding.bottom  number  0..200  default 16
tooltip.padding.left  number  0..200  default 8
tooltip.padding.top  number  0..200  default 8
tooltip.padding.right  number  0..200  default 8
tooltip.padding.bottom  number  0..200  default 8
button.normalFill  color  default [0.43662703,0.47312063,0.5468542,0.96]
button.hoveredFill  color  default [0.5271128,0.5838315,0.6799757,0.98]
button.pressedFill  color  default [0.6012434,0.66518503,0.76111215,0.98]
button.selectedFill  color  default [0.5370987,0.6180314,0.7353569,0.98]
button.disabledFill  color  default [0.38109183,0.38109183,0.38109183,0.6]
button.normalBorder  color  default [0.7220273,0.7857769,0.8756056,0.92]
button.hoveredBorder  color  default [0.8094681,0.8860039,0.9911565,1]
button.pressedBorder  color  default [0.8860039,0.93574095,1,1]
button.selectedBorder  color  default [0.8094681,0.8860039,0.9911565,1]
button.disabledBorder  color  default [0.6262097,0.6262097,0.6262097,0.55]
button.normalText  color  default [0.9776915,0.98669523,1,1]
button.hoveredText  color  default [1,1,1,1]
button.pressedText  color  default [1,1,1,1]
button.selectedText  color  default [1,1,1,1]
button.disabledText  color  default [1,1,1,0.45]
button.capturingFill  color  default [0.6799757,0.56572837,0.34919018,0.98]
button.capturingBorder  color  default [1,0.8962438,0.64995646,1]
button.capturingText  color  default [1,0.9911565,0.95468706,1]
panel.normalFill  color  default [0.27169976,0.29337204,0.34919018,0.94]
panel.hoveredFill  color  default [0,0,0,0]
panel.pressedFill  color  default [0,0,0,0]
panel.selectedFill  color  default [0,0,0,0]
panel.disabledFill  color  default [0,0,0,0]
panel.normalBorder  color  default [0.6799757,0.7353569,0.82097983,0.95]
panel.hoveredBorder  color  default [0.880825,0.9452768,1,1]
panel.pressedBorder  color  default [0.93092453,0.9776915,1,1]
panel.selectedBorder  color  default [0,0,0,0]
panel.disabledBorder  color  default [0,0,0,0]
panel.normalText  color  default [0.9776915,0.982207,0.9955912,1]
panel.hoveredText  color  default [1,1,1,1]
panel.pressedText  color  default [1,1,1,1]
panel.selectedText  color  default [1,1,1,1]
panel.disabledText  color  default [1,1,1,0.45]
panel.capturingFill  color  default [0,0,0,0]
panel.capturingBorder  color  default [0,0,0,0]
panel.capturingText  color  default [1,1,1,1]
row.normalFill  color  default [0,0,0,0]
row.hoveredFill  color  default [0.4845292,0.5468542,0.6342527,0.28]
row.pressedFill  color  default [0.56572837,0.6180314,0.7083696,0.42]
row.selectedFill  color  default [0.5063864,0.6012434,0.7353569,0.44]
row.disabledFill  color  default [0,0,0,0]
row.normalBorder  color  default [0,0,0,0]
row.hoveredBorder  color  default [0.7353569,0.826657,0.9776915,0.25]
row.pressedBorder  color  default [0.7977377,0.865042,1,0.35]
row.selectedBorder  color  default [0.8094681,0.8962438,1,0.55]
row.disabledBorder  color  default [0,0,0,0]
row.normalText  color  default [0.9639762,0.97314817,0.9911565,1]
row.hoveredText  color  default [0.982207,0.9911565,1,1]
row.pressedText  color  default [1,1,1,1]
row.selectedText  color  default [1,1,1,1]
row.disabledText  color  default [1,1,1,0.45]
row.capturingFill  color  default [0.7014107,0.56572837,0.31330416,0.48]
row.capturingBorder  color  default [1,0.8756056,0.6180314,0.78]
row.capturingText  color  default [1,0.982207,0.9260748,1]
scrollbar.track.normalFill  color  default [1,1,1,0.07]
scrollbar.track.hoveredFill  color  default [0,0,0,0]
scrollbar.track.pressedFill  color  default [0,0,0,0]
scrollbar.track.selectedFill  color  default [0,0,0,0]
scrollbar.track.disabledFill  color  default [0,0,0,0]
scrollbar.track.normalBorder  color  default [1,1,1,0.16]
scrollbar.track.hoveredBorder  color  default [0,0,0,0]
scrollbar.track.pressedBorder  color  default [0,0,0,0]
scrollbar.track.selectedBorder  color  default [0,0,0,0]
scrollbar.track.disabledBorder  color  default [0,0,0,0]
scrollbar.track.normalText  color  default [1,1,1,1]
scrollbar.track.hoveredText  color  default [1,1,1,1]
scrollbar.track.pressedText  color  default [1,1,1,1]
scrollbar.track.selectedText  color  default [1,1,1,1]
scrollbar.track.disabledText  color  default [1,1,1,0.45]
scrollbar.track.capturingFill  color  default [0,0,0,0]
scrollbar.track.capturingBorder  color  default [0,0,0,0]
scrollbar.track.capturingText  color  default [1,1,1,1]
scrollbar.thumb.normalFill  color  default [0.7220273,0.7857769,0.8756056,0.55]
scrollbar.thumb.hoveredFill  color  default [0.7977377,0.8756056,0.982207,0.82]
scrollbar.thumb.pressedFill  color  default [0.865042,0.9260748,1,0.92]
scrollbar.thumb.selectedFill  color  default [0,0,0,0]
scrollbar.thumb.disabledFill  color  default [0,0,0,0]
scrollbar.thumb.normalBorder  color  default [0.8962438,0.93574095,1,0.3]
scrollbar.thumb.hoveredBorder  color  default [0.95468706,0.97314817,1,0.6]
scrollbar.thumb.pressedBorder  color  default [1,1,1,0.72]
scrollbar.thumb.selectedBorder  color  default [0,0,0,0]
scrollbar.thumb.disabledBorder  color  default [0,0,0,0]
scrollbar.thumb.normalText  color  default [1,1,1,1]
scrollbar.thumb.hoveredText  color  default [1,1,1,1]
scrollbar.thumb.pressedText  color  default [1,1,1,1]
scrollbar.thumb.selectedText  color  default [1,1,1,1]
scrollbar.thumb.disabledText  color  default [1,1,1,0.45]
scrollbar.thumb.capturingFill  color  default [0,0,0,0]
scrollbar.thumb.capturingBorder  color  default [0,0,0,0]
scrollbar.thumb.capturingText  color  default [1,1,1,1]
tooltip.normalFill  color  default [0.31330416,0.33183002,0.38109183,0.96]
tooltip.hoveredFill  color  default [0,0,0,0]
tooltip.pressedFill  color  default [0,0,0,0]
tooltip.selectedFill  color  default [0,0,0,0]
tooltip.disabledFill  color  default [0,0,0,0]
tooltip.normalBorder  color  default [0.7977377,0.84338915,0.9162735,0.9]
tooltip.hoveredBorder  color  default [0,0,0,0]
tooltip.pressedBorder  color  default [0,0,0,0]
tooltip.selectedBorder  color  default [0,0,0,0]
tooltip.disabledBorder  color  default [0,0,0,0]
tooltip.normalText  color  default [0.9911565,0.9911565,1,1]
tooltip.hoveredText  color  default [1,1,1,1]
tooltip.pressedText  color  default [1,1,1,1]
tooltip.selectedText  color  default [1,1,1,1]
tooltip.disabledText  color  default [1,1,1,0.45]
tooltip.capturingFill  color  default [0,0,0,0]
tooltip.capturingBorder  color  default [0,0,0,0]
tooltip.capturingText  color  default [1,1,1,1]
button.skin.enabled  bool  default false
button.skin.nineSlice  bool  default false
button.skin.tile  bool  default false
button.skin.atlas  string  default ""
button.skin.region  string  default ""
button.skin.hoverRegion  string  default ""
button.skin.pressedRegion  string  default ""
button.skin.selectedRegion  string  default ""
button.skin.brightness  number  0..16  default 1
button.skin.hoverBrightness  number  0..16  default 1.15
button.skin.pressedBrightness  number  0..16  default 0.8
button.skin.selectedBrightness  number  0..16  default 1
button.skin.rotation  number  0..3  default 0
button.skin.cornerScale  number  0..4  default 0
button.skin.contentInset  number  0..128  default 0
button.skin.border.left  number  0..256  default 0
button.skin.border.top  number  0..256  default 0
button.skin.border.right  number  0..256  default 0
button.skin.border.bottom  number  0..256  default 0
button.skin.border  number  0..256  default 0  (sets all four edges at once)
panel.skin.enabled  bool  default false
panel.skin.nineSlice  bool  default false
panel.skin.tile  bool  default false
panel.skin.atlas  string  default ""
panel.skin.region  string  default ""
panel.skin.hoverRegion  string  default ""
panel.skin.pressedRegion  string  default ""
panel.skin.selectedRegion  string  default ""
panel.skin.brightness  number  0..16  default 1
panel.skin.hoverBrightness  number  0..16  default 1.15
panel.skin.pressedBrightness  number  0..16  default 0.8
panel.skin.selectedBrightness  number  0..16  default 1
panel.skin.rotation  number  0..3  default 0
panel.skin.cornerScale  number  0..4  default 0
panel.skin.contentInset  number  0..128  default 0
panel.skin.border.left  number  0..256  default 0
panel.skin.border.top  number  0..256  default 0
panel.skin.border.right  number  0..256  default 0
panel.skin.border.bottom  number  0..256  default 0
panel.skin.border  number  0..256  default 0  (sets all four edges at once)
slider.trackSkin.enabled  bool  default false
slider.trackSkin.nineSlice  bool  default false
slider.trackSkin.tile  bool  default false
slider.trackSkin.atlas  string  default ""
slider.trackSkin.region  string  default ""
slider.trackSkin.hoverRegion  string  default ""
slider.trackSkin.pressedRegion  string  default ""
slider.trackSkin.selectedRegion  string  default ""
slider.trackSkin.brightness  number  0..16  default 1
slider.trackSkin.hoverBrightness  number  0..16  default 1.15
slider.trackSkin.pressedBrightness  number  0..16  default 0.8
slider.trackSkin.selectedBrightness  number  0..16  default 1
slider.trackSkin.rotation  number  0..3  default 0
slider.trackSkin.cornerScale  number  0..4  default 0
slider.trackSkin.contentInset  number  0..128  default 0
slider.trackSkin.border.left  number  0..256  default 0
slider.trackSkin.border.top  number  0..256  default 0
slider.trackSkin.border.right  number  0..256  default 0
slider.trackSkin.border.bottom  number  0..256  default 0
slider.trackSkin.border  number  0..256  default 0  (sets all four edges at once)
slider.thumbSkin.enabled  bool  default false
slider.thumbSkin.nineSlice  bool  default false
slider.thumbSkin.tile  bool  default false
slider.thumbSkin.atlas  string  default ""
slider.thumbSkin.region  string  default ""
slider.thumbSkin.hoverRegion  string  default ""
slider.thumbSkin.pressedRegion  string  default ""
slider.thumbSkin.selectedRegion  string  default ""
slider.thumbSkin.brightness  number  0..16  default 1
slider.thumbSkin.hoverBrightness  number  0..16  default 1.15
slider.thumbSkin.pressedBrightness  number  0..16  default 0.8
slider.thumbSkin.selectedBrightness  number  0..16  default 1
slider.thumbSkin.rotation  number  0..3  default 0
slider.thumbSkin.cornerScale  number  0..4  default 0
slider.thumbSkin.contentInset  number  0..128  default 0
slider.thumbSkin.border.left  number  0..256  default 0
slider.thumbSkin.border.top  number  0..256  default 0
slider.thumbSkin.border.right  number  0..256  default 0
slider.thumbSkin.border.bottom  number  0..256  default 0
slider.thumbSkin.border  number  0..256  default 0  (sets all four edges at once)
checkbox.frameSkin.enabled  bool  default false
checkbox.frameSkin.nineSlice  bool  default false
checkbox.frameSkin.tile  bool  default false
checkbox.frameSkin.atlas  string  default ""
checkbox.frameSkin.region  string  default ""
checkbox.frameSkin.hoverRegion  string  default ""
checkbox.frameSkin.pressedRegion  string  default ""
checkbox.frameSkin.selectedRegion  string  default ""
checkbox.frameSkin.brightness  number  0..16  default 1
checkbox.frameSkin.hoverBrightness  number  0..16  default 1.15
checkbox.frameSkin.pressedBrightness  number  0..16  default 0.8
checkbox.frameSkin.selectedBrightness  number  0..16  default 1
checkbox.frameSkin.rotation  number  0..3  default 0
checkbox.frameSkin.cornerScale  number  0..4  default 0
checkbox.frameSkin.contentInset  number  0..128  default 0
checkbox.frameSkin.border.left  number  0..256  default 0
checkbox.frameSkin.border.top  number  0..256  default 0
checkbox.frameSkin.border.right  number  0..256  default 0
checkbox.frameSkin.border.bottom  number  0..256  default 0
checkbox.frameSkin.border  number  0..256  default 0  (sets all four edges at once)
checkbox.checkSkin.enabled  bool  default false
checkbox.checkSkin.nineSlice  bool  default false
checkbox.checkSkin.tile  bool  default false
checkbox.checkSkin.atlas  string  default ""
checkbox.checkSkin.region  string  default ""
checkbox.checkSkin.hoverRegion  string  default ""
checkbox.checkSkin.pressedRegion  string  default ""
checkbox.checkSkin.selectedRegion  string  default ""
checkbox.checkSkin.brightness  number  0..16  default 1
checkbox.checkSkin.hoverBrightness  number  0..16  default 1.15
checkbox.checkSkin.pressedBrightness  number  0..16  default 0.8
checkbox.checkSkin.selectedBrightness  number  0..16  default 1
checkbox.checkSkin.rotation  number  0..3  default 0
checkbox.checkSkin.cornerScale  number  0..4  default 0
checkbox.checkSkin.contentInset  number  0..128  default 0
checkbox.checkSkin.border.left  number  0..256  default 0
checkbox.checkSkin.border.top  number  0..256  default 0
checkbox.checkSkin.border.right  number  0..256  default 0
checkbox.checkSkin.border.bottom  number  0..256  default 0
checkbox.checkSkin.border  number  0..256  default 0  (sets all four edges at once)
radio.frameSkin.enabled  bool  default false
radio.frameSkin.nineSlice  bool  default false
radio.frameSkin.tile  bool  default false
radio.frameSkin.atlas  string  default ""
radio.frameSkin.region  string  default ""
radio.frameSkin.hoverRegion  string  default ""
radio.frameSkin.pressedRegion  string  default ""
radio.frameSkin.selectedRegion  string  default ""
radio.frameSkin.brightness  number  0..16  default 1
radio.frameSkin.hoverBrightness  number  0..16  default 1.15
radio.frameSkin.pressedBrightness  number  0..16  default 0.8
radio.frameSkin.selectedBrightness  number  0..16  default 1
radio.frameSkin.rotation  number  0..3  default 0
radio.frameSkin.cornerScale  number  0..4  default 0
radio.frameSkin.contentInset  number  0..128  default 0
radio.frameSkin.border.left  number  0..256  default 0
radio.frameSkin.border.top  number  0..256  default 0
radio.frameSkin.border.right  number  0..256  default 0
radio.frameSkin.border.bottom  number  0..256  default 0
radio.frameSkin.border  number  0..256  default 0  (sets all four edges at once)
radio.dotSkin.enabled  bool  default false
radio.dotSkin.nineSlice  bool  default false
radio.dotSkin.tile  bool  default false
radio.dotSkin.atlas  string  default ""
radio.dotSkin.region  string  default ""
radio.dotSkin.hoverRegion  string  default ""
radio.dotSkin.pressedRegion  string  default ""
radio.dotSkin.selectedRegion  string  default ""
radio.dotSkin.brightness  number  0..16  default 1
radio.dotSkin.hoverBrightness  number  0..16  default 1.15
radio.dotSkin.pressedBrightness  number  0..16  default 0.8
radio.dotSkin.selectedBrightness  number  0..16  default 1
radio.dotSkin.rotation  number  0..3  default 0
radio.dotSkin.cornerScale  number  0..4  default 0
radio.dotSkin.contentInset  number  0..128  default 0
radio.dotSkin.border.left  number  0..256  default 0
radio.dotSkin.border.top  number  0..256  default 0
radio.dotSkin.border.right  number  0..256  default 0
radio.dotSkin.border.bottom  number  0..256  default 0
radio.dotSkin.border  number  0..256  default 0  (sets all four edges at once)
tabs.headSkin.enabled  bool  default false
tabs.headSkin.nineSlice  bool  default false
tabs.headSkin.tile  bool  default false
tabs.headSkin.atlas  string  default ""
tabs.headSkin.region  string  default ""
tabs.headSkin.hoverRegion  string  default ""
tabs.headSkin.pressedRegion  string  default ""
tabs.headSkin.selectedRegion  string  default ""
tabs.headSkin.brightness  number  0..16  default 1
tabs.headSkin.hoverBrightness  number  0..16  default 1.15
tabs.headSkin.pressedBrightness  number  0..16  default 0.8
tabs.headSkin.selectedBrightness  number  0..16  default 1
tabs.headSkin.rotation  number  0..3  default 0
tabs.headSkin.cornerScale  number  0..4  default 0
tabs.headSkin.contentInset  number  0..128  default 0
tabs.headSkin.border.left  number  0..256  default 0
tabs.headSkin.border.top  number  0..256  default 0
tabs.headSkin.border.right  number  0..256  default 0
tabs.headSkin.border.bottom  number  0..256  default 0
tabs.headSkin.border  number  0..256  default 0  (sets all four edges at once)
tabs.pageSkin.enabled  bool  default false
tabs.pageSkin.nineSlice  bool  default false
tabs.pageSkin.tile  bool  default false
tabs.pageSkin.atlas  string  default ""
tabs.pageSkin.region  string  default ""
tabs.pageSkin.hoverRegion  string  default ""
tabs.pageSkin.pressedRegion  string  default ""
tabs.pageSkin.selectedRegion  string  default ""
tabs.pageSkin.brightness  number  0..16  default 1
tabs.pageSkin.hoverBrightness  number  0..16  default 1.15
tabs.pageSkin.pressedBrightness  number  0..16  default 0.8
tabs.pageSkin.selectedBrightness  number  0..16  default 1
tabs.pageSkin.rotation  number  0..3  default 0
tabs.pageSkin.cornerScale  number  0..4  default 0
tabs.pageSkin.contentInset  number  0..128  default 0
tabs.pageSkin.border.left  number  0..256  default 0
tabs.pageSkin.border.top  number  0..256  default 0
tabs.pageSkin.border.right  number  0..256  default 0
tabs.pageSkin.border.bottom  number  0..256  default 0
tabs.pageSkin.border  number  0..256  default 0  (sets all four edges at once)
dropdown.skin.enabled  bool  default false
dropdown.skin.nineSlice  bool  default false
dropdown.skin.tile  bool  default false
dropdown.skin.atlas  string  default ""
dropdown.skin.region  string  default ""
dropdown.skin.hoverRegion  string  default ""
dropdown.skin.pressedRegion  string  default ""
dropdown.skin.selectedRegion  string  default ""
dropdown.skin.brightness  number  0..16  default 1
dropdown.skin.hoverBrightness  number  0..16  default 1.15
dropdown.skin.pressedBrightness  number  0..16  default 0.8
dropdown.skin.selectedBrightness  number  0..16  default 1
dropdown.skin.rotation  number  0..3  default 0
dropdown.skin.cornerScale  number  0..4  default 0
dropdown.skin.contentInset  number  0..128  default 0
dropdown.skin.border.left  number  0..256  default 0
dropdown.skin.border.top  number  0..256  default 0
dropdown.skin.border.right  number  0..256  default 0
dropdown.skin.border.bottom  number  0..256  default 0
dropdown.skin.border  number  0..256  default 0  (sets all four edges at once)
scrollbar.trackSkin.enabled  bool  default false
scrollbar.trackSkin.nineSlice  bool  default false
scrollbar.trackSkin.tile  bool  default false
scrollbar.trackSkin.atlas  string  default ""
scrollbar.trackSkin.region  string  default ""
scrollbar.trackSkin.hoverRegion  string  default ""
scrollbar.trackSkin.pressedRegion  string  default ""
scrollbar.trackSkin.selectedRegion  string  default ""
scrollbar.trackSkin.brightness  number  0..16  default 1
scrollbar.trackSkin.hoverBrightness  number  0..16  default 1.15
scrollbar.trackSkin.pressedBrightness  number  0..16  default 0.8
scrollbar.trackSkin.selectedBrightness  number  0..16  default 1
scrollbar.trackSkin.rotation  number  0..3  default 0
scrollbar.trackSkin.cornerScale  number  0..4  default 0
scrollbar.trackSkin.contentInset  number  0..128  default 0
scrollbar.trackSkin.border.left  number  0..256  default 0
scrollbar.trackSkin.border.top  number  0..256  default 0
scrollbar.trackSkin.border.right  number  0..256  default 0
scrollbar.trackSkin.border.bottom  number  0..256  default 0
scrollbar.trackSkin.border  number  0..256  default 0  (sets all four edges at once)
scrollbar.thumbSkin.enabled  bool  default false
scrollbar.thumbSkin.nineSlice  bool  default false
scrollbar.thumbSkin.tile  bool  default false
scrollbar.thumbSkin.atlas  string  default ""
scrollbar.thumbSkin.region  string  default ""
scrollbar.thumbSkin.hoverRegion  string  default ""
scrollbar.thumbSkin.pressedRegion  string  default ""
scrollbar.thumbSkin.selectedRegion  string  default ""
scrollbar.thumbSkin.brightness  number  0..16  default 1
scrollbar.thumbSkin.hoverBrightness  number  0..16  default 1.15
scrollbar.thumbSkin.pressedBrightness  number  0..16  default 0.8
scrollbar.thumbSkin.selectedBrightness  number  0..16  default 1
scrollbar.thumbSkin.rotation  number  0..3  default 0
scrollbar.thumbSkin.cornerScale  number  0..4  default 0
scrollbar.thumbSkin.contentInset  number  0..128  default 0
scrollbar.thumbSkin.border.left  number  0..256  default 0
scrollbar.thumbSkin.border.top  number  0..256  default 0
scrollbar.thumbSkin.border.right  number  0..256  default 0
scrollbar.thumbSkin.border.bottom  number  0..256  default 0
scrollbar.thumbSkin.border  number  0..256  default 0  (sets all four edges at once)
tooltip.skin.enabled  bool  default false
tooltip.skin.nineSlice  bool  default false
tooltip.skin.tile  bool  default false
tooltip.skin.atlas  string  default ""
tooltip.skin.region  string  default ""
tooltip.skin.hoverRegion  string  default ""
tooltip.skin.pressedRegion  string  default ""
tooltip.skin.selectedRegion  string  default ""
tooltip.skin.brightness  number  0..16  default 1
tooltip.skin.hoverBrightness  number  0..16  default 1.15
tooltip.skin.pressedBrightness  number  0..16  default 0.8
tooltip.skin.selectedBrightness  number  0..16  default 1
tooltip.skin.rotation  number  0..3  default 0
tooltip.skin.cornerScale  number  0..4  default 0
tooltip.skin.contentInset  number  0..128  default 0
tooltip.skin.border.left  number  0..256  default 0
tooltip.skin.border.top  number  0..256  default 0
tooltip.skin.border.right  number  0..256  default 0
tooltip.skin.border.bottom  number  0..256  default 0
tooltip.skin.border  number  0..256  default 0  (sets all four edges at once)
textField.skin.enabled  bool  default false
textField.skin.nineSlice  bool  default false
textField.skin.tile  bool  default false
textField.skin.atlas  string  default ""
textField.skin.region  string  default ""
textField.skin.hoverRegion  string  default ""
textField.skin.pressedRegion  string  default ""
textField.skin.selectedRegion  string  default ""
textField.skin.brightness  number  0..16  default 1
textField.skin.hoverBrightness  number  0..16  default 1.15
textField.skin.pressedBrightness  number  0..16  default 0.8
textField.skin.selectedBrightness  number  0..16  default 1
textField.skin.rotation  number  0..3  default 0
textField.skin.cornerScale  number  0..4  default 0
textField.skin.contentInset  number  0..128  default 0
textField.skin.border.left  number  0..256  default 0
textField.skin.border.top  number  0..256  default 0
textField.skin.border.right  number  0..256  default 0
textField.skin.border.bottom  number  0..256  default 0
textField.skin.border  number  0..256  default 0  (sets all four edges at once)
window.skin.enabled  bool  default false
window.skin.nineSlice  bool  default false
window.skin.tile  bool  default false
window.skin.atlas  string  default ""
window.skin.region  string  default ""
window.skin.hoverRegion  string  default ""
window.skin.pressedRegion  string  default ""
window.skin.selectedRegion  string  default ""
window.skin.brightness  number  0..16  default 1
window.skin.hoverBrightness  number  0..16  default 1.15
window.skin.pressedBrightness  number  0..16  default 0.8
window.skin.selectedBrightness  number  0..16  default 1
window.skin.rotation  number  0..3  default 0
window.skin.cornerScale  number  0..4  default 0
window.skin.contentInset  number  0..128  default 0
window.skin.border.left  number  0..256  default 0
window.skin.border.top  number  0..256  default 0
window.skin.border.right  number  0..256  default 0
window.skin.border.bottom  number  0..256  default 0
window.skin.border  number  0..256  default 0  (sets all four edges at once)
window.titleSkin.enabled  bool  default false
window.titleSkin.nineSlice  bool  default false
window.titleSkin.tile  bool  default false
window.titleSkin.atlas  string  default ""
window.titleSkin.region  string  default ""
window.titleSkin.hoverRegion  string  default ""
window.titleSkin.pressedRegion  string  default ""
window.titleSkin.selectedRegion  string  default ""
window.titleSkin.brightness  number  0..16  default 1
window.titleSkin.hoverBrightness  number  0..16  default 1.15
window.titleSkin.pressedBrightness  number  0..16  default 0.8
window.titleSkin.selectedBrightness  number  0..16  default 1
window.titleSkin.rotation  number  0..3  default 0
window.titleSkin.cornerScale  number  0..4  default 0
window.titleSkin.contentInset  number  0..128  default 0
window.titleSkin.border.left  number  0..256  default 0
window.titleSkin.border.top  number  0..256  default 0
window.titleSkin.border.right  number  0..256  default 0
window.titleSkin.border.bottom  number  0..256  default 0
window.titleSkin.border  number  0..256  default 0  (sets all four edges at once)
popup.skin.enabled  bool  default false
popup.skin.nineSlice  bool  default false
popup.skin.tile  bool  default false
popup.skin.atlas  string  default ""
popup.skin.region  string  default ""
popup.skin.hoverRegion  string  default ""
popup.skin.pressedRegion  string  default ""
popup.skin.selectedRegion  string  default ""
popup.skin.brightness  number  0..16  default 1
popup.skin.hoverBrightness  number  0..16  default 1.15
popup.skin.pressedBrightness  number  0..16  default 0.8
popup.skin.selectedBrightness  number  0..16  default 1
popup.skin.rotation  number  0..3  default 0
popup.skin.cornerScale  number  0..4  default 0
popup.skin.contentInset  number  0..128  default 0
popup.skin.border.left  number  0..256  default 0
popup.skin.border.top  number  0..256  default 0
popup.skin.border.right  number  0..256  default 0
popup.skin.border.bottom  number  0..256  default 0
popup.skin.border  number  0..256  default 0  (sets all four edges at once)
button.radius  number  0..1000  default 0  (sets all four edges at once)
button.radius.topLeft  number  0..1000  default 0
button.radius.topRight  number  0..1000  default 0
button.radius.bottomRight  number  0..1000  default 0
button.radius.bottomLeft  number  0..1000  default 0
panel.radius  number  0..1000  default 0  (sets all four edges at once)
panel.radius.topLeft  number  0..1000  default 0
panel.radius.topRight  number  0..1000  default 0
panel.radius.bottomRight  number  0..1000  default 0
panel.radius.bottomLeft  number  0..1000  default 0
tooltip.maxWidth  number  0..2000  default 260
tooltip.border  number  0..64  default 1
overlay.floatingFill  color  default [0,0,0,0]
animation.capturePulseSpeed  number  0..1000  default 4
animation.hoverFadeSpeed  number  0..1000  default 10
animation.selectionFadeSpeed  number  0..1000  default 12
layout.minPanelWidth  number  0..4000  default 120
layout.minPanelHeight  number  0..4000  default 80
layout.minButtonWidth  number  0..4000  default 90
layout.minButtonHeight  number  0..4000  default 26
scrollbar.minThumbHeight  number  0..4000  default 22
scrollbar.maxThumbHeight  number  0..4000  default 0
scrollbar.fixedThumbWidth  number  0..4000  default 0
scrollbar.fixedThumbHeight  number  0..4000  default 0
scrollbar.fixedTrackHeight  number  0..4000  default 0
scrollbar.thumbCenterInset  number  0..4000  default 0
scrollbar.border  number  0..64  default 1
scrollbar.thumbInset  number  0..200  default 1
scrollbar.showWhenNotNeeded  bool  default false
layout.itemGap  number  0..200  default 8
layout.panelGap  number  0..200  default 8
layout.contentGap  number  0..200  default 8
layout.indent  number  0..200  default 16
scrollbar.width  number  0..100  default 10
text.sectionHeader  color  default [0.865042,0.9162735,1,1]
text.footer  color  default [0.93092453,0.9452768,0.97314817,1]
text.status  color  default [0.865042,0.9639762,0.865042,1]
textField.selectionFill  color  default [0.15686274,0.4588235,0.72156864,0.7]
```
<!-- field-reference-end -->

## Conventions

- **The canvas is Y-down.** Position 0,0 is the top left, y grows toward the bottom; the projection you pass to `Render` is `ortho(0, w, h, 0, -1, 1)`. Game worlds are often Y-up: convert with `worldY = canvasH - canvasY` at the boundary. `SetYDownAll(true)` on the fonts.
- **Colours are linear.** The renderers write them to an sRGB target. Colour values authored as 8-bit sRGB (a hex code, a colour picker) go through `SRGB(r, g, b, a)` or `SRGBHex(0xRRGGBB)` from `color_srgb.h`; a raw `0.5` in a theme is much brighter than a 50% grey on screen. Alpha is not converted. Colour art loads as sRGB.
- **Atlas V.** The sprite renderers put `uv.y` at the top of the quad. On a texture whose row 0 is at v = 1 (the OpenGL flipped upload), the atlas cache stores `uv.y = 1 - y/H` and `uv.w = 1 - (y+h)/H`, the larger value first, each axis flipped on its own; on Vulkan with no flip it stores `y/H` and `(y+h)/H`. The backend reports which through `UITextureBackend::FlippedV()`. Nine-patch cells accept the negative direction.
- **Text is measured and drawn with the same numbers.** Widgets only measure through the font set and store a text command; the renderer draws it later with the font backend. Do not size a widget with one scale and draw with another.
- **Draw order.** Stacking scope, then scope creation order, then layer, then `zOrder`, then emission order. Anything that paints over a whole screen must open a `UIDrawStackScope`.

## Known limits

- One GUI per process. The text-event and navigation queues, the focus group, tooltip state, inspector, style editor and the active theme are process-wide. Several `UIContext` objects work, with their own widget state and tooltip dwell, but they share those.
- Edit keys keep Win32 virtual-key numbering. A platform that is not Windows maps its keys to those numbers.
- A new window accepts input one frame after it first appears.
- The Linux platform file is the in-memory default plus the host's cursor and clipboard functions (its logic is tested on Windows and under g++ on Linux, and `example\hello_gui` has installed it in a Linux window under WSLg). The shared `window` module has both (`SetCursorShape`, `GetClipboardText`, `SetClipboardText`).
- The texture loaders decode with `png_loader`, which reads PNG only, and upload RGBA8 only; no compressed formats, no texture arrays, no anisotropic filtering, and no zip archive paths (a path is a file).
- UI documents default their theme name to `kenney`, a theme this module does not ship. A host that uses documents registers its own theme under the name the document asks for (`RegisterScreenTheme`), or sets the document's `theme` field before it is resolved. An unknown name falls back to `default` and logs an error.
- Regenerating `shaders\gui_spirv.h` needs `glslangValidator` and `glslc` of the versions named in `shaders\gen_gui_spirv.py`; the output bytes depend on the compiler version. The committed header is the source of truth, and `python shaders\gen_gui_spirv.py --check` says whether this machine's tools reproduce it. `winfont_common.glsl` exists twice, in `font\` and in `shaders\`; keep the two identical (`tests\check_standalone.py` checks).
- The shared repository has no frame-limiter module, so each host writes its own (the example's is `example\hello_frame_limiter.h`, about 40 lines of `<chrono>` and `<thread>`). The `window` module gives the display's refresh rate (`display_refresh.h`; 0 on Linux when unknown) and `vk_core` says whether a limiter is needed (`VK_NeedsFrameLimiter`); nothing paces the loop for the host.
- See "What has been tested, and what has not" below for what has and has not run.

## Example

`example\` is a complete program for Windows and Linux on this module and nothing else of a game: `hello_gui` opens a `window` module window and shows one `UIContext` window (menu bar, label, checkbox, slider, text field, a modal popup, an image and a button skinned from an atlas through a skin file, `hello.skin.json`) on OpenGL 4.5 or Vulkan, with scripted checks. `example\build.bat [run|selftest]` builds it on Windows; `bash example/build_linux.sh [run|selftest]` on Linux (X11 and Wayland); `bash example/build-flatpak.sh` makes a Flatpak bundle, and `example\README.md` has the arguments and a run sheet for a SteamOS machine. It is also the worked list of what a host does (`hello_gui.cpp` input and frame loop, `hello_vk.cpp` and `hello_gl.cpp` the two backends, `hello_demo.cpp` the widgets, `hello_platform.h` with `hello_win32.cpp` and `hello_linux.cpp` what differs per system).

## Tests

```
gui\tests\build_and_run.bat [c++17|c++20] [noproof]
```

On Windows: MSVC (found through `vswhere`), Python 3 on `PATH`, and `arial.ttf` in the Windows font folder (or set `GUI_TEST_FONT` to another `.ttf`). It runs, in order: `check_standalone.py` (include seams); `shaders\gen_gui_spirv.py --check` (SKIP when `glslangValidator` or `glslc` is missing); `tests\run_suites.py`, which compiles and runs 25 native suites against this repository's sources only and then the mutation proofs, each of which disables one behaviour in a copy of one source and requires the named assertion to fail (`noproof` leaves those out). It also compiles the README sketch. Exit code 0 only if everything passes. No GPU, no window; output goes to `tests\build\`. `tests\fixtures\` holds two UI documents and an input-action table copied from the engine, used as test data.

On Linux (g++, Python 3; the same suites):

```
wsl.exe -d Ubuntu -- bash -lc "cd /mnt/c/path/to/this/repo/gui && bash tests/build_and_run_linux.sh [c++17|c++20] [noproof]"
```

(or run `bash tests/build_and_run_linux.sh` from this folder on a Linux machine). It runs `check_standalone.py`, the shader check (SKIP without `glslangValidator` / `glslc`) and `tests/run_suites.py --gcc`, the same runner and the same suite list as on Windows with the compiler call in one place; it needs `g++`, `python3`, the system `GL/glcorearb.h`, and a TrueType font (a DejaVu font found with `fc-match` or in the usual folders; `GUI_TEST_FONT` overrides it; no test depends on Arial's metrics). Build output goes to `~/build/gui` (`GUI_BUILD_DIR` overrides), never beside the sources. Besides the suites it compiles, without linking or running, `ui_renderer_gl.cpp`, `winfont_backend_gl.cpp`, `winfont_gl4_impl.cpp`, `ui_texture_gl.cpp` (against a generated `gui_gl_loader.h` that includes the system `<GL/glcorearb.h>`), `ui_renderer_vk.cpp`, `winfont_backend_vk.cpp`, `ui_texture_vk.cpp`, `ui_platform_linux.cpp` and `ui_input_mapper_adapter.cpp`. The mutation proofs run under g++ too. Warnings are not errors: the summary counts g++'s warning kinds.

## What has been tested, and what has not

- Built and tested with MSVC on Windows 11, C++17 (C++20 with `/Zc:char8_t-`): the 25 native suites listed by `tests\run_suites.py --list` (widgets, windows, text editing, documents, draw order and batching, atlas cache, file picker, inspector and style editor, platform and input, PNG decode and texture row order, the Linux platform file, the font backend binding), the mutation proofs, the include-seam check, the shader header check, and a compile of the frame-loop sketch. They need no GPU and no window.
- The style editor's skin tools ("Save as skin", the Overwrite button, the Skin art window with its draggable guides) were exercised only by synthetic input in those suites (a fake pointer, a fake texture backend); no person has used them with a mouse on a screen, and no frame of them has been looked at.
- On Windows, `example\hello_gui` (see `example\README.md`) compiled and linked every source in the "Files to compile" table except the Linux platform file and the `input` adapter, and ran the module on a GPU for the first time in this repository: Windows 11, MSVC, one NVIDIA GeForce RTX 4070 Ti (OpenGL 4.5.0 core with a debug context, driver 610.88; Vulkan 1.4 device, so the 1.3 path), on both backends. Run: the OpenGL renderer, font backend and texture loader (`ui_renderer_gl.cpp`, `winfont_backend_gl.cpp`, `ui_texture_gl.cpp`), the Vulkan renderer, font backend and texture loader (`ui_renderer_vk.cpp`, `winfont_backend_vk.cpp`, `ui_texture_vk.cpp`), `ui_platform_win32.cpp` (the modifier-key query is called every frame, but no script holds a modifier; the cursor shape for the arrow and the text beam, through `WM_SETCURSOR`), and through them the core: a window, a menu bar and menu, a modal popup, buttons, a checkbox, a slider, a text field (typing, End, Backspace), an image and a nine-patch skinned button from a PNG atlas (sRGB, upright on both backends), clicks, Escape, resize to four sizes, minimize and restore. With the Khronos validation layer 1.4.363 and synchronization validation on (confirmed active by the program): 0 validation errors and 0 warnings on every Vulkan run; with the OpenGL debug context on: no error message and no `glGetError`. The failure paths of both texture loaders ran (a missing atlas, both files: the atlas cache logs one error line naming the JSON file, as re-checked on 2026-12-14 on Windows and Linux; nothing else breaks). The two backends' pictures of one frame differ in 311 of 518400 pixels (the backend's name in a label, and the rounded corners of the skinned button by at most 15 levels). What the run found is under "What the host provides" (fonts, sRGB framebuffer on OpenGL) and "Known limits". After that run the two defects it found were fixed in the source (2026-12-14): a backend bound to a font now survives baking, and the four OpenGL shaders that said `#version 450 compatibility` now say `#version 450 core`. The core-profile shaders were validated offline as OpenGL GLSL (`glslangValidator`, all six sources), and have run on Windows (NVIDIA, OpenGL 4.5 core context) in `example\hello_gui` (selftest and `--shot`, the picture identical to the one before the change) and in the engine's regression gate; they have NOT been compiled by a Mesa driver or run on Linux since the change.
- Linux, under WSLg on that Windows machine (2026-12-14): `example\hello_gui`, built from an empty folder by `build_linux.sh` (g++ 15.2, CMake, Ninja, every module source the Windows build compiles, with `ui_platform_linux.cpp` instead of the Win32 file), ran on Mesa 26.0.8 **llvmpipe, a CPU driver, not a GPU** (OpenGL 4.5 on llvmpipe in a compatibility-profile context, which the example then asked for because of the old shaders; Vulkan 1.4 on the Vulkan loader's llvmpipe), on the window module's X11 backend (XWayland) and on its native Wayland backend (Weston). Both graphics backends ran `--shot`, `--script=resize` and `--script=input` to exit code 0 on both window backends (Vulkan with the Khronos validation layer and synchronization validation active: 0 messages; OpenGL with debug output on: 0 messages), and `--script=minimize` SKIPPED on both (WSLg's X11 window manager ignores the iconify request; a Wayland client cannot minimize itself through the window module). The screenshots were looked at: every widget present, text upright, the atlas star upright, the skinned button with its atlas art, the clear colour 29, 34, 47 as on Windows; the X11 and Wayland pictures are pixel-identical to each other on each backend; against Windows they differ only in text (DejaVu Sans instead of Arial) and by one level in the popup's dimmed background. The same program was packaged as a Flatpak (`org.freedesktop.Platform//26.08`, Mesa 26.2.8 llvmpipe inside the sandbox) and its selftest passed there with Vulkan validation skipped (the runtime has no layer). That bundle (built at commit 151275f) predates the two defect fixes and the core-context request, so it is stale: no current bundle exists, and a new one must be built with `bash example/build-flatpak.sh` on a Linux machine from commit 8f9a8ef or later (the last source change) before any SteamOS run (a bundle built before the shaders became core profile, commit c02a0c0, tests the old code and proves nothing about the core path). What this run found in the module: the GL shaders needed a compatibility context on Mesa (fixed since, untested on Linux, see the bullet above), and `native_window` and the font code collide at link time (both written up under "Linux" in "What the host provides").
- SteamOS, 2026-12-16: the owner ran the `hello_gui` Flatpak (commit 2d18356) on a SteamOS machine and reported no errors and a good picture. The session type and the pointer shapes were not noted. The next line was written before that run.
- Not run by anything: any real Linux GPU (AMD, Intel, NVIDIA on Linux, radeonsi, RADV, ANV, a Mesa hardware driver); SteamOS, gamescope, Plasma or GNOME sessions; a person using the window, on either system (a real keyboard, mouse or touch screen); the system clipboard on either system and cursor shapes on Linux (neither exists there); any GPU on Windows but that one; the double-click time, and a framebuffer scale other than 1 in the example, the module's texture loaders compared against the loader of the program the module came from (the module's PNG path was not compared with that program's on its atlases), the widgets the example does not draw (combos, list boxes, tabs, trees, tooltips, the file picker, UI documents, the inspector and style editor, the layout saver (the example switches saving off), the retained widgets and `UIRetainedHost_Set`); the `input` adapter; the Vulkan HDR scene format; nearest-filter atlases. The HDR10 output path has never run on a real HDR display. Earlier GPU runs of the same code were done in the program the module was extracted from, on one NVIDIA GPU, with OpenGL 4.5 and Vulkan 1.3.
- Linux, g++ only: `tests/build_and_run_linux.sh` on WSL2 Ubuntu (g++ 15.2.0, C++17) builds and runs the 21 native suites that existed then (the font backend suite added since has not been run under g++) with the mutation proofs, with a DejaVu Sans font (so none of the checks needs Arial's metrics), and compiles (object files only) the OpenGL and Vulkan renderers, font backends and texture loaders, the Linux platform file and the `input` adapter. The core, the font code, `sys_dir`, `atomic_file` and the Linux platform file therefore run on Linux through those suites; no other Linux distribution, compiler (clang, g++ C++20) or version was tried. `ui_platform_win32.cpp` is Windows-only and not compiled there; `example\hello_gui` has since been ported and run on Linux (the bullet above). Other statements about Linux in this file describe what is intended.
- The tests need an Arial font file in the Windows font folder, or `GUI_TEST_FONT` pointing at another `.ttf` file.

## Licence

MIT (see the repository `LICENSE`), except two files that keep their authors' notices and are listed in `THIRD_PARTY.md`: `third_party\json.hpp` (nlohmann/json, MIT) and `third_party\stb_truetype.h` (Sean Barrett, MIT or public domain). Copy those notices with the module. The `math` module it needs is MIT.
