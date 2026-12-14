// SPDX-License-Identifier: MIT
// hello_demo.cpp - see hello_demo.h.
#include "hello_demo.h"

#include <algorithm>

#include "screen_theme.h"
#include "sys_log.h"
#include "ui_draw.h"

namespace
{
    constexpr const char* kAtlasName = "hello";
    constexpr const char* kSkinThemeName = "hello-skin";

    // The theme this program registers: the shipped dark theme plus a button
    // skin that names regions of the example atlas. Skins are theme-wide (every
    // UIContext::Button reads g_screenTheme.buttonSkin), so Build() switches the
    // skin on only around the one button that should use it.
    ScreenTheme MakeHelloSkinTheme()
    {
        ScreenTheme theme = MakeWindowsDarkScreenTheme();
        theme.name = kSkinThemeName;

        UIChromeSkin& skin = theme.buttonSkin;
        skin.enabled = true;
        skin.atlasName = kAtlasName;
        skin.regionName = "button_normal";
        skin.hoverRegionName = "button_hover";
        skin.pressedRegionName = "button_pressed";
        skin.isNinePatch = true;      // the corner sizes come from the atlas JSON
        skin.normalBrightness = 1.0f;
        skin.hoverBrightness = 1.0f;  // the hover and pressed states have their own art
        skin.pressedBrightness = 1.0f;
        return theme;
    }
}

HelloDemo::~HelloDemo()
{
    Shutdown();
}

bool HelloDemo::Init(UITextureBackend* textures, const Options& options, const char* backendName)
{
    backendName_ = backendName ? backendName : "";
    openModalFirst_ = options.openModal;

    // Themes first: the built-in three, then this program's own.
    RegisterAllScreenThemes();
    RegisterScreenTheme(kSkinThemeName, &MakeHelloSkinTheme);

    // The texture backend must be installed before the first atlas is registered.
    // The atlas is optional: when it cannot be loaded the module logs why (one
    // error line) and the skinned button and the image are left out.
    UIAtlas_SetTextureBackend(textures);
    atlasLoaded_ = textures != nullptr && !options.atlasPng.empty() &&
                   UIAtlas_Register(kAtlasName, options.atlasPng, options.atlasJson, UIATLAS_FILTER_LINEAR);

    SetActiveScreenTheme(atlasLoaded_ ? kSkinThemeName : "windows-dark");

    // No UIFontSet::SetBackendAll here: baking a font clears the font's own
    // backend pointer, so the fonts use winfont's default backend, which the
    // graphics backend installed with UseGL or UseVK.
    fonts_.CreateAll();
    fonts_.SetYDownAll(true);   // the UI canvas is Y-down
    const char* ttf = options.fontPath.c_str();
    if (!fonts_.InitUI(18, ttf) || !fonts_.InitHUD(16, ttf) ||
        !fonts_.InitTitle(30, ttf) || !fonts_.InitDebug(14, ttf))
    {
        LOG_ERROR("cannot build the fonts from \"%s\"", ttf);
        fonts_.Destroy();
        UIAtlas_ShutdownAll();
        return false;
    }
    styles_.ResetDefaults();

    ui_.Bind(input_, g_uiTheme, fonts_);
    if (!options.layoutPath.empty())
        ui_.SetLayoutPath(options.layoutPath);
    initialized_ = true;
    return true;
}

void HelloDemo::Shutdown()
{
    if (!initialized_)
        return;
    initialized_ = false;
    UIAtlas_ShutdownAll();   // before the device or the GL context goes away
    fonts_.Destroy();        // the fonts' atlases live in the font backend
}

bool HelloDemo::ModalRect(Rect2D& out)
{
    // The modal panel is the largest panel fill drawn in the overlay scope.
    // (UIContext has no accessor for a popup's rectangle.)
    bool found = false;
    float bestArea = 0.f;
    for (const UIDrawCommand& cmd : ui_.DrawList().Commands())
    {
        if (cmd.type != UIDrawCommandType::Rect || cmd.stackLevel != UIDrawLayer::Overlay ||
            cmd.rect.layer != UIDrawLayer::PanelBack)
            continue;
        const float area = cmd.rect.rect.width * cmd.rect.rect.height;
        if (area > bestArea)
        {
            bestArea = area;
            out = cmd.rect.rect;
            found = true;
        }
    }
    return found;
}

void HelloDemo::Build(int canvasW, int canvasH, float dt)
{
    // Maps the client-pixel pointer into the canvas and drains the text and key queues.
    input_.BeginFrame(false, canvasW, canvasH);
    ui_.SetCanvasSize(Vec2(static_cast<float>(canvasW), static_cast<float>(canvasH)));
    ui_.Begin(dt);

    g_screenTheme.buttonSkin.enabled = false;   // plain buttons, except the one below

    const unsigned flags = UIWindow_Movable | UIWindow_NoSavedLayout;
    if (ui_.BeginWindow("Hello gui", Rect2D(24.f, 24.f, 440.f, 430.f), flags))
    {
        const UIId modalId = ui_.GetId("hello-modal");

        if (ui_.BeginMenuBar())
        {
            if (ui_.BeginMenu("File"))
            {
                if (ui_.MenuItem("Open dialog"))
                    modalRequested_ = true;
                if (ui_.MenuItem("Quit"))
                    quit_ = true;
                ui_.EndMenu();
            }
            ui_.EndMenuBar();
        }

        ui_.Label(("Hello from the gui module (" + backendName_ + ")").c_str());
        ui_.Checkbox("Enabled", checked_);
        rects_.check = ui_.LastItemRect();
        ui_.SliderFloat("Volume", volume_, 0.f, 1.f);
        ui_.InputText("Name", name_);
        rects_.name = ui_.LastItemRect();

        if (ui_.Button("Open modal popup"))
            modalRequested_ = true;
        rects_.open = ui_.LastItemRect();
        ui_.SameLine();

        // The second button takes its art from the atlas through the theme above.
        // With no atlas it is an ordinary button.
        g_screenTheme.buttonSkin.enabled = atlasLoaded_;
        if (ui_.Button("Skinned button"))
            ++clicks_;
        rects_.skinned = ui_.LastItemRect();
        g_screenTheme.buttonSkin.enabled = false;

        ui_.Label(("Skinned button clicks: " + std::to_string(clicks_)).c_str());

        UIAtlasRegion icon;
        if (atlasLoaded_ && UIAtlas_FindRegion(kAtlasName, "icon", icon))
            ui_.Image(icon.texture, Vec2(64.f, 64.f), icon.uv);
        else
            ui_.Label("(atlas image not loaded)");

        if (openModalFirst_)
        {
            openModalFirst_ = false;
            modalRequested_ = true;
        }
        if (modalRequested_)
        {
            modalRequested_ = false;
            ui_.OpenPopup(modalId);
        }
        modalOpen_ = false;
        if (ui_.BeginPopupModal(modalId, "Modal popup"))
        {
            modalOpen_ = true;
            ui_.Label("This popup blocks the window behind it.");
            ui_.Label("Close it with the button or Escape.");
            if (ui_.Button("Close") || modalCloseRequested_)
            {
                modalCloseRequested_ = false;
                ui_.CloseCurrentPopup();
            }
            ui_.EndPopup();
        }
    }
    ui_.EndWindow();
    ui_.End();
}
