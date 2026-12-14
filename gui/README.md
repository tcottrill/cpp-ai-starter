# gui

A C++17 GUI toolkit for programs that draw their own frame: an immediate-mode context (`UIContext`) with windows, menus, popups, text fields, lists, tabs, trees, tooltips and a layout saver; an older set of retained widgets; a draw list with layers and stacking scopes; themes; UTF-8 text editing with undo and clipboard; a JSON UI document system with a runtime and an editor model; an inspector and a style editor; and the text system it draws with (`winfont`: stb_truetype atlas, measure, styled draw). Renderers for OpenGL 4.5 and for Vulkan (on `vk_core`) and a Win32 platform backend are included. MIT, except the two third-party files named under "Licence".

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
  backends/    ui_renderer_gl.*  ui_renderer_vk.*  ui_platform_win32.*  ui_input_mapper_adapter.*
  shaders/     GLSL sources, gui_spirv.h (generated), gen_gui_spirv.py
  third_party/ json.hpp, stb_truetype.h
  tests/       native tests, build_and_run.bat
```

The renderers are not called `gui_renderer_*` and there is no `gui_platform_linux`: file names were not changed when the code left the engine. The engine's own `UIRenderer` facade (a thin switch between the GL and Vulkan renderer, taking an engine render context) is not part of this module. Use `UIRendererGL` or `UIRendererVK` directly.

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
| `vk_core`, `vk_core\third_party`, `vk_pipeline_variants` | Vulkan files only; define `VK_NO_PROTOTYPES` |
| `input` | the mapper adapter only (`input_mapper.h`) |

No file in the module includes an engine header, a rendering library, `rawinput` or any OS header outside the Win32 platform backend, `atomic_file.cpp` and `sys_dir.cpp`. `tests\check_standalone.py` checks that, and that every include resolves under this table. Defines: `NOMINMAX` on Windows. The language is C++17. A C++20 build must keep `char8_t` a plain alias (`/Zc:char8_t-` on MSVC; the equivalent switch for other compilers has not been tried): the sources put `u8` literals and `path::u8string()` results into `std::string`.

## Files to compile

| Part | Files |
|---|---|
| Core | every `core\*.cpp` (36 files). Compile all of them: the immediate widgets use the retained ones |
| Font | `font\winfont_gl4_impl.cpp`: the one translation unit that defines `WINFONT_IMPLEMENTATION` (stb_truetype and the `winfont` statics). Needed with either renderer |
| OpenGL | `font\winfont_backend_gl.cpp`, `backends\ui_renderer_gl.cpp` |
| Vulkan | `font\winfont_backend_vk.cpp`, `backends\ui_renderer_vk.cpp` |
| Windows platform | `backends\ui_platform_win32.cpp` (clipboard, cursors, double-click time, modifier keys) |
| `input` adapter | `backends\ui_input_mapper_adapter.cpp`, with `input\input_mapper.cpp` and `input\input_names.cpp` |
| Siblings | `sys_log\sys_log.cpp` always; the `vk_core` sources (see its README) for Vulkan |

`gui_spirv.h` is already generated; nothing in `shaders\` is compiled. Libraries: `user32` for the Windows pieces; the Vulkan loader is opened at run time by `vk_core`.

## Sibling modules

| Module | Needed by |
|---|---|
| `math` | everything (`rect2d.h`, `MathUtils.h`, `color_srgb.h`) |
| `sys_log` | everything (`LOG_*`; link `sys_log.cpp`, or provide `Log::write`) |
| `utf8conv` | `backends\ui_platform_win32.cpp` |
| `vk_core`, `vk_pipeline_variants` | the two Vulkan files, `backends\ui_renderer_vk.*` and `font\winfont_backend_vk.*` |
| `input` | only `backends\ui_input_mapper_adapter.*` |
| `inifile` | the tests (`input_mapper.cpp` is built with it there) |

`png_loader` is not used yet: the module ships no texture loader (see `UITextureBackend` below).

## What the host provides

**Both backends**

1. `UIFontSet` and fonts. Create the font backend first (`winfont::GLFontBackend::Init()` with a current GL context, or `winfont::VulkanFontBackend::Init(ctx)`), then `UIFontSet::CreateAll()`, `SetBackendAll(&backend)`, `SetYDownAll(true)` and `InitUI` / `InitHUD` / `InitTitle` / `InitDebug` with a TrueType file. The module ships no font file. Text roles map to the `ui`, `title` and `debug` fonts.
2. Canvas size, every frame. `UIContext::SetCanvasSize(Vec2)`; `UIInputState::BeginFrame(false, logicalW, logicalH)` (the logical size the pointer is mapped into); the renderer's `SetScreenSize(canvasW, canvasH)` and, on Vulkan, the font backend's own `VulkanFontBackend::SetScreenSize(canvasW, canvasH)`. The argument of every `SetScreenSize` is the CANVAS size in UI pixels: the same width and height given to `UIContext::SetCanvasSize`, to `BeginFrame` as the logical size, and used for the projection. It is not the size of the window or the swapchain. The Vulkan viewport and scissor, and the GL scissor, are the canvas size times the framebuffer scale, so passing the real target size as well as a scale applies the scale twice. `SetFramebufferScale(sx, sy)` on the renderer and on the font backend (call it before `Render`) carries the ratio of real target pixels to canvas pixels: target = canvas x scale. Example: a 1920 x 1080 canvas drawn into a 3840 x 2160 target passes `SetScreenSize(1920, 1080)` and `SetFramebufferScale(2, 2)`. `1, 1` when the canvas is the framebuffer; set it back to `1, 1` after `Render` if later draws in the frame are 1:1. The Vulkan font backend does not take its size from the renderer, so call its `SetScreenSize` too; left unset it falls back to the swapchain extent and then multiplies by the scale, which is wrong whenever the canvas differs from the swapchain. The GL font backend has no `SetScreenSize`: it takes the canvas size from the font set (`UIFontSet::SetScreenSizeAll`, which `Render` calls with the renderer's size), uses the host's `glViewport`, and scales only its scissor by `SetFramebufferScale`. The default canvas is 1920 x 1080 until `SetCanvasSize` is called. The `UIRetainedHost::canvas` has the same default.
3. An input sample: `UIInput_SetSampler(sampler)` with `UIInputSample (*)(bool asOpenGLCoords)`. Fill `x`, `y` (client pixels), `clientWidth`, `clientHeight`, `leftDown`, `rightDown`, `middleDown`, `wheelAccum` (a running counter), `focused`, `keyMods` (`UIPlatformWin32_KeyMods()` on Windows) and `timeSeconds`. Without a sampler every frame reads as an empty sample.
4. Text and key events, from the window: `UITextInputEvents::PushChar(utf16CodeUnit)` for characters and `PushEditKey(vk, modifiers)` for edit keys (numbers are Win32 virtual-key values); `UINavigationEvents::Push(UINavigationKey)` for navigation keys and `UINavigationEvents::SetHeld(keys)` for keys currently held (`UINavigationWin32::TryMapVirtualKey` maps a virtual key to a `UINavigationKey`). The queues are drained by `UIInputState::BeginFrame`.
5. Textures. Install a `UITextureBackend` (`Load`, `Destroy`, `FlippedV`) with `UIAtlas_SetTextureBackend(&backend)` before the first `UIAtlas_Register`, and call `UIAtlas_ShutdownAll()` before the graphics device goes away. `UITextureId` is what the renderer hands to the GPU: on OpenGL the texture name, on Vulkan `(uintptr_t)const VkTexture*`. `FlippedV()` must say whether row 0 of the loaded image is at v = 1 (true for the usual OpenGL upload with a vertical flip; false for Vulkan with no flip); the atlas cache flips the region V values to match (see `LESSONS.md`). Colour textures are sRGB.
6. Themes: `RegisterAllScreenThemes()` once, then `SetActiveScreenTheme(name)`. Three themes ship: `default`, `windows-light`, `windows-dark`. A program with its own themes calls `RegisterScreenTheme(name, factory)` first. The active theme is `g_screenTheme`, with its colours mirrored in `g_uiTheme` (both defined by the module); bind widgets to `g_uiTheme`.
7. Retained `ConfirmDialog` and other retained code that needs a draw list, an input state and fonts: `UIRetainedHost_Set({ &drawList, &input, &fonts, Vec2(w, h) })` once. Before that call the retained dialog does nothing.

**OpenGL**

- A header named `gui_gl_loader.h` on the include path, which includes the program's OpenGL loader (a generated one from `glgen`, glew, glad). The module ships none; the GL files include it and need OpenGL 4.5 functions (DSA, persistent mapping).
- `winfont::GLFontBackend::OnFrameBegin()` once per frame, before any text is drawn, and `renderer.SetScreenSize(canvasW, canvasH)` (canvas size, see item 2). Start-up: `fontBackend.Init()` and `renderer.Init()` with the context current, then the font set. Shutdown while the context is still current: `UIAtlas_ShutdownAll()`, `UIFontSet::Destroy()`, `renderer.Shutdown()`, `fontBackend.Shutdown()`.

**Vulkan**

- A `vk_core` context. `UIRendererVK::Init(ctx)` and `VulkanFontBackend::Init(ctx)` after `VK_Init`.
- Once per frame, after `VK_BeginFrame` and before the first `Render`: `renderer.SetFrameContext(ctx, f.cmd, f.imageIndex, f.frameIndex)`, `fontBackend.SetFrameContext(...)` with the same values, then `renderer.SetScreenSize(canvasW, canvasH)` and `fontBackend.SetScreenSize(canvasW, canvasH)` (the canvas size, not the swapchain size; see item 2). Without the frame context `Render` does nothing. Call `SetFrameContext` exactly once per frame, before the first `Render`: both functions reset the frame slot's vertex write heads, so a second call after a `Render` makes the next draws overwrite vertices the earlier draws still read. Several `Render` calls in one frame (several draw lists) are fine after one `SetFrameContext`.
- A screen pass open when `Render` is called (`VK_BeginScreenPass` or `VK_EnsureScreenPass`): the renderer draws into the open pass and never opens or ends one. Its pipelines come from `vk_pipeline_variants` per target format (SDR and HDR scene format are both built).
- Start-up: `fontBackend.Init(ctx)` (baking a font creates its atlas through it), `renderer.Init(ctx)`, then the font set. Shutdown: `UIAtlas_ShutdownAll()`, `UIFontSet::Destroy()` (the fonts' atlases), `renderer.Shutdown(ctx)`, `fontBackend.Shutdown(ctx)`, then `VK_Shutdown`.

**Windows**

- `UIPlatformWin32_Install(hwnd, gameCursor)` once, `UIPlatformWin32_Shutdown()` at exit. The cursor shape the UI wants is chosen per frame; the host forwards `WM_SETCURSOR` for the client area: `SetCursor(UIPlatformWin32_Cursor(gameCursor))` and return `TRUE`. Without it the cursor never changes shape (text beam, resize, move).
- Clipboard and double-click time come from the same backend. Without `UIPlatformWin32_Install` (and on a platform with no backend, as intended on Linux) `UIPlatform` is an in-memory default: copy and paste work inside the program only, no cursor change, a fixed double-click time. A different platform layer can implement `UIPlatform` and pass it to `UIPlatform_Set`.

**With the `input` module** (optional): `UIInputMapperAdapter_Install(&mapper)` once and `UIInputMapperAdapter_Fill(input)` each frame right after `input.BeginFrame(...)`. It copies the actions `ui_left`, `ui_right`, `ui_up`, `ui_down`, `ui_next`, `ui_prev`, `ui_accept` and `ui_back` (pressed and held) into `input.actionNav`, and routes text-field navigation suppression to `InputMapper::SetSuppressed`. Register those eight actions in your mapper. Without the adapter, raw keys pushed through `UINavigationEvents` still navigate (arrows, Tab, Enter, Escape); gamepads and rebinding are what you lose, and widgets that read only the action fields (`UIFocusGroup`, the modal helper in `ui_modal.h`) do not respond to the keyboard.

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

// Steps shared by both backends. The font backend is created and Init'ed by
// the caller first, because baking a font creates its atlas through it.
static bool GuiInit(Gui& g, winfont::IFontBackend& fontBackend, const char* ttf)
{
    RegisterAllScreenThemes();                 // default, windows-light, windows-dark
    SetActiveScreenTheme("windows-dark");      // fills g_screenTheme and g_uiTheme
    UIInput_SetSampler(SampleInput);           // the host's input sample

    g.fonts.CreateAll();
    g.fonts.SetBackendAll(&fontBackend);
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

// Start-up and shutdown order, Vulkan: font backend Init, renderer Init, GuiInit;
// shutdown is the reverse (UIAtlas_ShutdownAll first, then fonts.Destroy(),
// renderer.Shutdown(ctx), fontBackend.Shutdown(ctx), VK_Shutdown).
static bool StartVk(Gui& g, UIRendererVK& renderer, winfont::VulkanFontBackend& fontBackend,
                    VkContext& ctx, const char* ttf)
{
    return fontBackend.Init(ctx) && renderer.Init(ctx) && GuiInit(g, fontBackend, ttf);
}

static bool StartGl(Gui& g, UIRendererGL& renderer, winfont::GLFontBackend& fontBackend, const char* ttf)
{
    return fontBackend.Init() && renderer.Init() && GuiInit(g, fontBackend, ttf);
}

static void StopVk(Gui& g, UIRendererVK& renderer, winfont::VulkanFontBackend& fontBackend, VkContext& ctx)
{
    UIAtlas_ShutdownAll();
    g.fonts.Destroy();
    renderer.Shutdown(ctx);
    fontBackend.Shutdown(ctx);
}

static void StopGl(Gui& g, UIRendererGL& renderer, winfont::GLFontBackend& fontBackend)
{
    UIAtlas_ShutdownAll();
    g.fonts.Destroy();
    renderer.Shutdown();
    fontBackend.Shutdown();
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
- No Linux platform backend. The intent is that on Linux `UIPlatform` stays the in-memory default: no system clipboard and no cursor shapes (nothing has been run there). The shared `window` module has neither yet.
- No texture loader: the host implements `UITextureBackend` (a PNG loader and a texture upload). Texture loaders for the two backends are planned.
- UI documents default their theme name to `kenney`, a theme this module does not ship. A host that uses documents registers its own theme under the name the document asks for (`RegisterScreenTheme`), or sets the document's `theme` field before it is resolved. An unknown name falls back to `default` and logs an error.
- Regenerating `shaders\gui_spirv.h` needs `glslangValidator` and `glslc` of the versions named in `shaders\gen_gui_spirv.py`; the output bytes depend on the compiler version. The committed header is the source of truth, and `python shaders\gen_gui_spirv.py --check` says whether this machine's tools reproduce it. `winfont_common.glsl` exists twice, in `font\` and in `shaders\`; keep the two identical (`tests\check_standalone.py` checks).
- See "What has been tested, and what has not" below for what has and has not run.

## Tests

```
gui\tests\build_and_run.bat [c++17|c++20] [noproof]
```

MSVC (found through `vswhere`), Python 3 on `PATH`, and `arial.ttf` in the Windows font folder (or set `GUI_TEST_FONT` to another `.ttf`). It runs, in order: `check_standalone.py` (include seams); `shaders\gen_gui_spirv.py --check` (SKIP when `glslangValidator` or `glslc` is missing); `tests\run_suites.py`, which compiles and runs 20 native suites against this repository's sources only and then the mutation proofs, each of which disables one behaviour in a copy of one source and requires the named assertion to fail (`noproof` leaves those out). It also compiles the README sketch. Exit code 0 only if everything passes. No GPU, no window; output goes to `tests\build\`. `tests\fixtures\` holds two UI documents and an input-action table copied from the engine, used as test data.

## What has been tested, and what has not

- Built and tested with MSVC on Windows 11, C++17 (C++20 with `/Zc:char8_t-`): the 20 native suites listed by `tests\run_suites.py --list` (widgets, windows, text editing, documents, draw order and batching, atlas cache, file picker, inspector and style editor, platform and input), the mutation proofs, the include-seam check, the shader header check, and a compile of the frame-loop sketch. They need no GPU and no window.
- The Vulkan renderer, the Vulkan font backend and the Win32 platform file compile and link in this repository, but no GPU test runs here. GPU runs were done in the program the module was extracted from, on one NVIDIA GPU, with OpenGL 4.5 and Vulkan 1.3. The HDR10 output path has never run on a real HDR display.
- The two OpenGL `.cpp` files (`ui_renderer_gl.cpp`, `winfont_backend_gl.cpp`) have never been compiled in this repository, because the module has no GL loader; only their headers are parsed, through a stand-in loader header in the README sketch test.
- Nothing has been built or run on Linux yet: not the core, not the font code, not `sys_dir` or `atomic_file`. Statements about Linux in this file describe what is intended.
- The tests need an Arial font file in the Windows font folder, or `GUI_TEST_FONT` pointing at another `.ttf` file.

## Licence

MIT (see the repository `LICENSE`), except two files that keep their authors' notices and are listed in `THIRD_PARTY.md`: `third_party\json.hpp` (nlohmann/json, MIT) and `third_party\stb_truetype.h` (Sean Barrett, MIT or public domain). Copy those notices with the module.
