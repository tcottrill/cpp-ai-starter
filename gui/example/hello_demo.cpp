// SPDX-License-Identifier: MIT
// hello_demo.cpp - see hello_demo.h.
#include "hello_demo.h"

#include <algorithm>

#include <chrono>
#include <filesystem>
#include <fstream>

#include "screen_theme.h"
#include "sys_log.h"
#include "ui_draw.h"
#include "ui_skin_file.h"
#include "ui_theme_fields.h"

namespace
{
    constexpr const char* kAtlasName = "hello";
    constexpr const char* kSkinThemeName = "hello-skin";   // the "name" in hello.skin.json
    constexpr const char* kScratchSkinName = "hello-scratch";

    // The skin the program uses is the file hello.skin.json: the shipped dark theme plus
    // a button skin that names regions of the example atlas. Skins are theme-wide (every
    // UIContext::Button reads g_screenTheme.buttonSkin), so Build() switches the skin on
    // only around the one button that should use it.

    std::filesystem::path ScratchDir()
    {
        std::error_code ec;
        return std::filesystem::temp_directory_path(ec) / "hello_gui_skin_check";
    }
    std::string ScratchSkinText(const char* colour)
    {
        return std::string("{ \"skin\": 1, \"name\": \"") + kScratchSkinName + "\", \"base\": \"windows-dark\", "
               "\"style\": { \"button.normalText\": \"" + colour + "\" } }\n";
    }
    // The theme's normal button text colour as sRGB floats, or an empty vector.
    std::vector<float> ScratchTextColour()
    {
        if (!ScreenTheme_IsRegistered(kScratchSkinName))
            return {};
        const UIThemeField* field = UIThemeField_Find("button.normalText");
        if (!field)
            return {};
        const nlohmann::json value = field->read(MakeScreenThemeByName(kScratchSkinName));
        return { value[0].get<float>(), value[1].get<float>(), value[2].get<float>() };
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

    // Themes first: the built-in three. This program's own skin is a file.
    RegisterAllScreenThemes();

    // The texture backend should be installed before the skin file is loaded (a skin
    // loaded earlier queues its atlases until one is). The skin and its atlas are
    // optional: when the file or the art cannot be loaded the module logs why and the
    // skinned button and the image are left out.
    UIAtlas_SetTextureBackend(textures);
    const bool skinLoaded = textures != nullptr && !options.skinFile.empty() && UISkin_LoadFile(options.skinFile);
    atlasLoaded_ = skinLoaded && UIAtlas_IsRegistered(kAtlasName);

    SetActiveScreenTheme(atlasLoaded_ ? kSkinThemeName : "windows-dark");

    // No UIFontSet::SetBackendAll needed here: the fonts use winfont's default
    // backend, which the graphics backend installed with UseGL or UseVK. (A
    // backend bound with SetBackendAll would survive baking as well.)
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
    // No SetLayoutPath: the one window is UIWindow_NoSavedLayout, so no layout file is written.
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

int HelloDemo::ReloadSkins()
{
    lastReloadCount_ = UISkin_ReloadChanged();
    LOG_INFO("skins reloaded: %d changed", lastReloadCount_);
    return lastReloadCount_;
}

bool HelloDemo::PrepareSkinCheck()
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = ScratchDir();
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    const fs::path file = dir / "scratch.skin.json";
    {
        std::ofstream out(file, std::ios::binary);
        out << ScratchSkinText("#FF0000");
    }
    lastReloadCount_ = 0;
    if (!UISkin_LoadFile(file.generic_string()))
        return false;
    const std::vector<float> red = ScratchTextColour();
    if (red.size() != 3 || red[0] < 0.99f || red[1] > 0.01f)
        return false;
    // Change one colour in the scratch copy, with a modification time that is surely new.
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << ScratchSkinText("#00FF00");
    }
    fs::last_write_time(file, fs::last_write_time(file, ec) + std::chrono::seconds(30), ec);
    return true;
}

bool HelloDemo::SkinCheckPassed()
{
    const std::vector<float> green = ScratchTextColour();
    std::error_code ec;
    std::filesystem::remove_all(ScratchDir(), ec);
    return lastReloadCount_ >= 1 && green.size() == 3 && green[0] < 0.01f && green[1] > 0.99f;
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

        menuOpen_ = false;
        if (ui_.BeginMenuBar())
        {
            if (ui_.BeginMenu("File"))
            {
                menuOpen_ = true;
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
            if (ui_.Button("Close"))
                ui_.CloseCurrentPopup();
            ui_.EndPopup();
        }
    }
    ui_.EndWindow();
    ui_.End();
}
