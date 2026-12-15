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

No file in the module includes an engine header, a rendering library, `rawinput` or any OS header outside the Win32 platform backend, `atomic_file.cpp` and `sys_dir.cpp`. `tests\check_standalone.py` checks that, and that every include resolves under this table. Defines: `NOMINMAX` on Windows. The language is C++17. A C++20 build must keep `char8_t` a plain alias (`/Zc:char8_t-` on MSVC; g++ takes `-fno-char8_t`, which the g++ test runner uses for its C++20 mode; a g++ C++20 run has not been tried): the sources put `u8` literals and `path::u8string()` results into `std::string`.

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
| Linux platform | `backends\ui_platform_linux.cpp` (in-memory clipboard, no cursor change, 0.5 second double-click; no OS header, so it compiles on any system) |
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

1. `UIFontSet` and fonts. Create the font backend first and make it winfont's default backend: `winfont::UseGL()` with a current GL context, or `winfont::UseVK(ctx)` after `VK_Init`. Each makes the backend, runs its `Init`, installs it as the process-wide default (owned by `winfont`, deleted by `winfont::Shutdown()`) and returns the pointer, which is what you keep calling `SetFrameContext` and `SetScreenSize` on. Then `UIFontSet::CreateAll()`, `SetYDownAll(true)` and `InitUI` / `InitHUD` / `InitTitle` / `InitDebug` with a TrueType file. Either route works: bind a backend to one font (`Font::SetBackend`) or to a font set (`UIFontSet::SetBackendAll(&backend)`) before baking, or install the default backend as above; baking keeps a bound backend, and a bound backend wins over the default. With neither, `InitFromFile` logs one error line (no font backend is bound and none is installed as the default) and returns false. The module ships no font file. Text roles map to the `ui`, `title` and `debug` fonts.
2. Canvas size, every frame. `UIContext::SetCanvasSize(Vec2)`; `UIInputState::BeginFrame(false, logicalW, logicalH)` (the logical size the pointer is mapped into); the renderer's `SetScreenSize(canvasW, canvasH)` and, on Vulkan, the font backend's own `VulkanFontBackend::SetScreenSize(canvasW, canvasH)`. The argument of every `SetScreenSize` is the CANVAS size in UI pixels: the same width and height given to `UIContext::SetCanvasSize`, to `BeginFrame` as the logical size, and used for the projection. It is not the size of the window or the swapchain. The Vulkan viewport and scissor, and the GL scissor, are the canvas size times the framebuffer scale, so passing the real target size as well as a scale applies the scale twice. `SetFramebufferScale(sx, sy)` on the renderer and on the font backend (call it before `Render`) carries the ratio of real target pixels to canvas pixels: target = canvas x scale. Example: a 1920 x 1080 canvas drawn into a 3840 x 2160 target passes `SetScreenSize(1920, 1080)` and `SetFramebufferScale(2, 2)`. `1, 1` when the canvas is the framebuffer; set it back to `1, 1` after `Render` if later draws in the frame are 1:1. The Vulkan font backend does not take its size from the renderer, so call its `SetScreenSize` too; left unset it falls back to the swapchain extent and then multiplies by the scale, which is wrong whenever the canvas differs from the swapchain. The GL font backend has no `SetScreenSize`: it takes the canvas size from the font set (`UIFontSet::SetScreenSizeAll`, which `Render` calls with the renderer's size), uses the host's `glViewport`, and scales only its scissor by `SetFramebufferScale`. The default canvas is 1920 x 1080 until `SetCanvasSize` is called. The `UIRetainedHost::canvas` has the same default. At a scale above 1, text is sharper if the fonts are baked with more samples: `UIFontSet::SetBakeQualityAll(supersample, oversampleH, oversampleV)`, between `CreateAll()` and the font init calls (read once, at bake time); this has not been tried with the example.
3. An input sample: `UIInput_SetSampler(sampler)` with `UIInputSample (*)(bool asOpenGLCoords)`. Fill `x`, `y` (client pixels), `clientWidth`, `clientHeight`, `leftDown`, `rightDown`, `middleDown`, `wheelAccum` (a running counter), `focused`, `keyMods` (`UIPlatformWin32_KeyMods()` on Windows) and `timeSeconds`. Without a sampler every frame reads as an empty sample.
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

- `UIPlatformLinux_Install()` (`backends\ui_platform_linux.h`) once. It installs the portable `UIPlatform` and REPLACES any platform installed before it (it is `UIPlatform_Set(nullptr)`), so call it first, or not at all when the host installs its own `UIPlatform`; calling it again resets the platform and drops anything installed in between. The platform is: an in-memory clipboard (copy and paste work inside the program only), no cursor change and a 0.5 second double-click time. The system clipboard and the cursor shapes are not available, because the shared `window` module has no calls for them yet. The file includes no OS header and also compiles on Windows.
- Linking with the `window` module's Wayland backend: `native_window` compiles its own copy of `stb_truetype.h` with its functions at external linkage, and `winfont_gl4_impl.cpp` here defines the same `stbtt_*` names, so the link fails with `multiple definition of stbtt_...`. Compile `native_window`'s one file with `STBTT_STATIC` (stb's switch for internal linkage); a host that builds through CMake can set `target_compile_definitions(native_window_core PRIVATE STBTT_STATIC)` from outside, as `example\CMakeLists.txt` does. Setting it on this module's side does not work (`winfont.h` calls stb from inline code in every file that includes it).
- Modifier keys on Linux: the `window` module has no `GetKeyState`; keep a held-key table from `OnKeyDown` / `OnKeyUp` and fill `UIInputSample::keyMods` from it (`UI_KEYMOD_SHIFT`, `UI_KEYMOD_CTRL`, `UI_KEYMOD_ALT` from `ui_key_mods.h`), as `example\hello_linux.cpp` does.

**With the `input` module** (optional): `UIInputMapperAdapter_Install(&mapper)` once and `UIInputMapperAdapter_Fill(input)` each frame right after `input.BeginFrame(...)`. It copies the actions `ui_left`, `ui_right`, `ui_up`, `ui_down`, `ui_next`, `ui_prev`, `ui_accept` and `ui_back` (pressed and held) into `input.actionNav`, and routes text-field navigation suppression to `InputMapper::SetSuppressed`, which stops the mapper's KEYBOARD bindings from its next update (gamepad bindings keep working). Register those eight actions in your mapper. Without the adapter, raw keys pushed through `UINavigationEvents` still navigate (arrows, Tab, Enter, Escape); gamepads and rebinding are what you lose, and widgets that read only the action fields (`UIFocusGroup`, the modal helper in `ui_modal.h`) do not respond to the keyboard. A host that fills `actionNav` itself (without the adapter) must check `UIInput_NavSuppressed()` and leave keyboard-origin actions out while it is set, or arrow keys typed in a text field will move a focus group.

## A minimal frame loop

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
- The Linux platform file is the in-memory default under the Linux name: no system clipboard and no cursor shapes (its logic is tested on Windows and under g++ on Linux, and `example\hello_gui` has installed it in a Linux window under WSLg). The shared `window` module has neither yet.
- The texture loaders decode with `png_loader`, which reads PNG only, and upload RGBA8 only; no compressed formats, no texture arrays, no anisotropic filtering, and no zip archive paths (a path is a file).
- UI documents default their theme name to `kenney`, a theme this module does not ship. A host that uses documents registers its own theme under the name the document asks for (`RegisterScreenTheme`), or sets the document's `theme` field before it is resolved. An unknown name falls back to `default` and logs an error.
- Regenerating `shaders\gui_spirv.h` needs `glslangValidator` and `glslc` of the versions named in `shaders\gen_gui_spirv.py`; the output bytes depend on the compiler version. The committed header is the source of truth, and `python shaders\gen_gui_spirv.py --check` says whether this machine's tools reproduce it. `winfont_common.glsl` exists twice, in `font\` and in `shaders\`; keep the two identical (`tests\check_standalone.py` checks).
- The shared repository has no frame-limiter module, so each host writes its own (the example's is `example\hello_frame_limiter.h`, about 40 lines of `<chrono>` and `<thread>`). The `window` module gives the display's refresh rate (`display_refresh.h`; 0 on Linux when unknown) and `vk_core` says whether a limiter is needed (`VK_NeedsFrameLimiter`); nothing paces the loop for the host.
- See "What has been tested, and what has not" below for what has and has not run.

## Example

`example\` is a complete program for Windows and Linux on this module and nothing else of a game: `hello_gui` opens a `window` module window and shows one `UIContext` window (menu bar, label, checkbox, slider, text field, a modal popup, an image and a button skinned from an atlas through a registered theme) on OpenGL 4.5 or Vulkan, with scripted checks. `example\build.bat [run|selftest]` builds it on Windows; `bash example/build_linux.sh [run|selftest]` on Linux (X11 and Wayland); `bash example/build-flatpak.sh` makes a Flatpak bundle, and `example\README.md` has the arguments and a run sheet for a SteamOS machine. It is also the worked list of what a host does (`hello_gui.cpp` input and frame loop, `hello_vk.cpp` and `hello_gl.cpp` the two backends, `hello_demo.cpp` the widgets, `hello_platform.h` with `hello_win32.cpp` and `hello_linux.cpp` what differs per system).

## Tests

```
gui\tests\build_and_run.bat [c++17|c++20] [noproof]
```

On Windows: MSVC (found through `vswhere`), Python 3 on `PATH`, and `arial.ttf` in the Windows font folder (or set `GUI_TEST_FONT` to another `.ttf`). It runs, in order: `check_standalone.py` (include seams); `shaders\gen_gui_spirv.py --check` (SKIP when `glslangValidator` or `glslc` is missing); `tests\run_suites.py`, which compiles and runs 22 native suites against this repository's sources only and then the mutation proofs, each of which disables one behaviour in a copy of one source and requires the named assertion to fail (`noproof` leaves those out). It also compiles the README sketch. Exit code 0 only if everything passes. No GPU, no window; output goes to `tests\build\`. `tests\fixtures\` holds two UI documents and an input-action table copied from the engine, used as test data.

On Linux (g++, Python 3; the same suites):

```
wsl.exe -d Ubuntu -- bash -lc "cd /mnt/c/path/to/this/repo/gui && bash tests/build_and_run_linux.sh [c++17|c++20] [noproof]"
```

(or run `bash tests/build_and_run_linux.sh` from this folder on a Linux machine). It runs `check_standalone.py`, the shader check (SKIP without `glslangValidator` / `glslc`) and `tests/run_suites.py --gcc`, the same runner and the same suite list as on Windows with the compiler call in one place; it needs `g++`, `python3`, the system `GL/glcorearb.h`, and a TrueType font (a DejaVu font found with `fc-match` or in the usual folders; `GUI_TEST_FONT` overrides it; no test depends on Arial's metrics). Build output goes to `~/build/gui` (`GUI_BUILD_DIR` overrides), never beside the sources. Besides the suites it compiles, without linking or running, `ui_renderer_gl.cpp`, `winfont_backend_gl.cpp`, `winfont_gl4_impl.cpp`, `ui_texture_gl.cpp` (against a generated `gui_gl_loader.h` that includes the system `<GL/glcorearb.h>`), `ui_renderer_vk.cpp`, `winfont_backend_vk.cpp`, `ui_texture_vk.cpp`, `ui_platform_linux.cpp` and `ui_input_mapper_adapter.cpp`. The mutation proofs run under g++ too. Warnings are not errors: the summary counts g++'s warning kinds.

## What has been tested, and what has not

- Built and tested with MSVC on Windows 11, C++17 (C++20 with `/Zc:char8_t-`): the 22 native suites listed by `tests\run_suites.py --list` (widgets, windows, text editing, documents, draw order and batching, atlas cache, file picker, inspector and style editor, platform and input, PNG decode and texture row order, the Linux platform file, the font backend binding), the mutation proofs, the include-seam check, the shader header check, and a compile of the frame-loop sketch. They need no GPU and no window.
- On Windows, `example\hello_gui` (see `example\README.md`) compiled and linked every source in the "Files to compile" table except the Linux platform file and the `input` adapter, and ran the module on a GPU for the first time in this repository: Windows 11, MSVC, one NVIDIA GeForce RTX 4070 Ti (OpenGL 4.5.0 core with a debug context, driver 610.88; Vulkan 1.4 device, so the 1.3 path), on both backends. Run: the OpenGL renderer, font backend and texture loader (`ui_renderer_gl.cpp`, `winfont_backend_gl.cpp`, `ui_texture_gl.cpp`), the Vulkan renderer, font backend and texture loader (`ui_renderer_vk.cpp`, `winfont_backend_vk.cpp`, `ui_texture_vk.cpp`), `ui_platform_win32.cpp` (the modifier-key query is called every frame, but no script holds a modifier; the cursor shape for the arrow and the text beam, through `WM_SETCURSOR`), and through them the core: a window, a menu bar and menu, a modal popup, buttons, a checkbox, a slider, a text field (typing, End, Backspace), an image and a nine-patch skinned button from a PNG atlas (sRGB, upright on both backends), clicks, Escape, resize to four sizes, minimize and restore. With the Khronos validation layer 1.4.363 and synchronization validation on (confirmed active by the program): 0 validation errors and 0 warnings on every Vulkan run; with the OpenGL debug context on: no error message and no `glGetError`. The failure paths of both texture loaders ran (a missing atlas, both files: the atlas cache logs one error line naming the JSON file, as re-checked on 2026-12-14 on Windows and Linux; nothing else breaks). The two backends' pictures of one frame differ in 311 of 518400 pixels (the backend's name in a label, and the rounded corners of the skinned button by at most 15 levels). What the run found is under "What the host provides" (fonts, sRGB framebuffer on OpenGL) and "Known limits". After that run the two defects it found were fixed in the source (2026-12-14): a backend bound to a font now survives baking, and the four OpenGL shaders that said `#version 450 compatibility` now say `#version 450 core`. The core-profile shaders were validated offline as OpenGL GLSL (`glslangValidator`, all six sources), and have run on Windows (NVIDIA, OpenGL 4.5 core context) in `example\hello_gui` (selftest and `--shot`, the picture identical to the one before the change) and in the engine's regression gate; they have NOT been compiled by a Mesa driver or run on Linux since the change.
- Linux, under WSLg on that Windows machine (2026-12-14): `example\hello_gui`, built from an empty folder by `build_linux.sh` (g++ 15.2, CMake, Ninja, every module source the Windows build compiles, with `ui_platform_linux.cpp` instead of the Win32 file), ran on Mesa 26.0.8 **llvmpipe, a CPU driver, not a GPU** (OpenGL 4.5 on llvmpipe in a compatibility-profile context, which the example then asked for because of the old shaders; Vulkan 1.4 on the Vulkan loader's llvmpipe), on the window module's X11 backend (XWayland) and on its native Wayland backend (Weston). Both graphics backends ran `--shot`, `--script=resize` and `--script=input` to exit code 0 on both window backends (Vulkan with the Khronos validation layer and synchronization validation active: 0 messages; OpenGL with debug output on: 0 messages), and `--script=minimize` SKIPPED on both (WSLg's X11 window manager ignores the iconify request; a Wayland client cannot minimize itself through the window module). The screenshots were looked at: every widget present, text upright, the atlas star upright, the skinned button with its atlas art, the clear colour 29, 34, 47 as on Windows; the X11 and Wayland pictures are pixel-identical to each other on each backend; against Windows they differ only in text (DejaVu Sans instead of Arial) and by one level in the popup's dimmed background. The same program was packaged as a Flatpak (`org.freedesktop.Platform//26.08`, Mesa 26.2.8 llvmpipe inside the sandbox) and its selftest passed there with Vulkan validation skipped (the runtime has no layer). That bundle (built at commit 151275f) predates the two defect fixes and the core-context request, so it is stale: no current bundle exists, and a new one must be built with `bash example/build-flatpak.sh` on a Linux machine from commit 8f9a8ef or later (the last source change) before any SteamOS run (a bundle built before the shaders became core profile, commit c02a0c0, tests the old code and proves nothing about the core path). What this run found in the module: the GL shaders needed a compatibility context on Mesa (fixed since, untested on Linux, see the bullet above), and `native_window` and the font code collide at link time (both written up under "Linux" in "What the host provides").
- Not run by anything: any real Linux GPU (AMD, Intel, NVIDIA on Linux, radeonsi, RADV, ANV, a Mesa hardware driver); SteamOS, gamescope, Plasma or GNOME sessions; a person using the window, on either system (a real keyboard, mouse or touch screen); the system clipboard on either system and cursor shapes on Linux (neither exists there); any GPU on Windows but that one; the double-click time, and a framebuffer scale other than 1 in the example, the module's texture loaders compared against the loader of the program the module came from (the module's PNG path was not compared with that program's on its atlases), the widgets the example does not draw (combos, list boxes, tabs, trees, tooltips, the file picker, UI documents, the inspector and style editor, the layout saver (the example switches saving off), the retained widgets and `UIRetainedHost_Set`); the `input` adapter; the Vulkan HDR scene format; nearest-filter atlases. The HDR10 output path has never run on a real HDR display. Earlier GPU runs of the same code were done in the program the module was extracted from, on one NVIDIA GPU, with OpenGL 4.5 and Vulkan 1.3.
- Linux, g++ only: `tests/build_and_run_linux.sh` on WSL2 Ubuntu (g++ 15.2.0, C++17) builds and runs the 21 native suites that existed then (the font backend suite added since has not been run under g++) with the mutation proofs, with a DejaVu Sans font (so none of the checks needs Arial's metrics), and compiles (object files only) the OpenGL and Vulkan renderers, font backends and texture loaders, the Linux platform file and the `input` adapter. The core, the font code, `sys_dir`, `atomic_file` and the Linux platform file therefore run on Linux through those suites; no other Linux distribution, compiler (clang, g++ C++20) or version was tried. `ui_platform_win32.cpp` is Windows-only and not compiled there; `example\hello_gui` has since been ported and run on Linux (the bullet above). Other statements about Linux in this file describe what is intended.
- The tests need an Arial font file in the Windows font folder, or `GUI_TEST_FONT` pointing at another `.ttf` file.

## Licence

MIT (see the repository `LICENSE`), except two files that keep their authors' notices and are listed in `THIRD_PARTY.md`: `third_party\json.hpp` (nlohmann/json, MIT) and `third_party\stb_truetype.h` (Sean Barrett, MIT or public domain). Copy those notices with the module. The `math` module it needs is MIT.
