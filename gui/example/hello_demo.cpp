// SPDX-License-Identifier: MIT
// hello_demo.cpp - see hello_demo.h.
#include "hello_demo.h"

#include <algorithm>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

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

    // The skins are the files of the "skins" folder beside the atlas (see README.md).
    // hello.skin.json, the start-up skin, is the shipped dark theme plus a button skin that
    // names regions of the example atlas. Skins are theme-wide (every UIContext::Button
    // reads g_screenTheme.buttonSkin), so while the start-up look is on Build() switches the
    // button skin on only around the one button that should use it. Choosing a skin in the
    // drop-down turns that off: from then on a skin is drawn exactly as its file says.
    const char* const kBuiltInThemes[] = { "default", "windows-light", "windows-dark" };
    const char* const kSampleSkins[] = { "hello-skin", "sample-colours", "sample-light-roomy", "sample-art" };

    // The "name" of a skin file, read without loading it; empty when the file is not JSON
    // with a name (the loader reports that itself).
    std::string SkinFileName(const std::filesystem::path& file)
    {
        std::ifstream in(file, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const nlohmann::json doc = nlohmann::json::parse(text, nullptr, false, true);   // comments allowed
        if (doc.is_discarded() || !doc.is_object() || !doc.contains("name") || !doc["name"].is_string())
            return std::string();
        return doc["name"].get<std::string>();
    }

    std::string Truncate(std::string text, size_t most)
    {
        if (text.size() > most)
            text = text.substr(0, most - 3) + "...";
        return text;
    }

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

    // Themes first: the built-in three. This program's own skins are files.
    RegisterAllScreenThemes();

    // The texture backend should be installed before the skin files are loaded (a skin
    // loaded earlier queues its atlases until one is). The skins and the atlas are
    // optional: when a file or the art cannot be loaded the module logs why (and the
    // status line of the Skins window says so), the other skins still load, and the
    // skinned button and the image are left out when the atlas is missing.
    showSwitcher_ = options.showSwitcher;
    skinFolder_ = options.skinFolder;
    UIAtlas_SetTextureBackend(textures);
    skinsLoaded_ = (textures != nullptr && !skinFolder_.empty()) ? UISkin_LoadFolder(skinFolder_, &loadMessages_) : 0;
    atlasLoaded_ = ScreenTheme_IsRegistered(kSkinThemeName) && UIAtlas_IsRegistered(kAtlasName);
    RefreshSkinNames();
    UpdateStatus();

    // The start-up look: the dark skin with one skinned button. --skin= starts with any
    // skin or theme instead, and then no button is treated specially.
    startName_ = atlasLoaded_ ? kSkinThemeName : "windows-dark";
    startupLookAtStart_ = atlasLoaded_;
    if (!options.startSkin.empty())
    {
        if (ScreenTheme_IsRegistered(options.startSkin))
        {
            startName_ = options.startSkin;
            startupLookAtStart_ = false;
        }
        else
        {
            LOG_ERROR("--skin: no skin or theme named \"%s\"; starting with %s", options.startSkin.c_str(), startName_.c_str());
        }
    }
    ResetToStartupSkin();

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
    reloadMessages_.clear();
    lastReloadCount_ = UISkin_ReloadChanged(&reloadMessages_);
    LOG_INFO("skins reloaded: %d changed", lastReloadCount_);
    RefreshSkinNames();
    UpdateStatus();
    return lastReloadCount_;
}

// The drop-down's list: the built-in themes, then each skin file of the folder (in file
// name order) whose skin is registered. A file with an error registers nothing, so it
// is not listed; its message is in the status line and the log.
void HelloDemo::RefreshSkinNames()
{
    namespace fs = std::filesystem;
    skinNames_.assign(std::begin(kBuiltInThemes), std::end(kBuiltInThemes));
    if (skinFolder_.empty())
        return;
    std::error_code ec;
    std::vector<fs::path> files;
    for (fs::directory_iterator it(fs::u8path(skinFolder_), ec), end; !ec && it != end; it.increment(ec))
    {
        const std::string name = it->path().filename().generic_u8string();
        if (it->is_regular_file(ec) && name.size() > 10 && name.compare(name.size() - 10, 10, ".skin.json") == 0)
            files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& file : files)
    {
        const std::string name = SkinFileName(file);
        if (!name.empty() && ScreenTheme_IsRegistered(name) &&
            std::find(skinNames_.begin(), skinNames_.end(), name) == skinNames_.end())
            skinNames_.push_back(name);
    }
}

void HelloDemo::UpdateStatus()
{
    namespace fs = std::filesystem;
    int problems = 0;
    std::string first;
    for (const UISkinMessages* list : { &loadMessages_, &reloadMessages_ })
    {
        for (const UISkinMessage& m : *list)
        {
            ++problems;
            if (first.empty())
            {
                const std::string file = fs::u8path(m.file).filename().generic_u8string();
                first = file + ": " + (m.field.empty() ? "" : m.field + ": ") + m.text;
            }
        }
    }
    status_ = std::to_string(skinsLoaded_) + " skin file(s) loaded";
    if (skinFolder_.empty())
        status_ += " (no skins folder)";
    status_ += problems == 0 ? ", no problems." : ", " + std::to_string(problems) + " problem(s):";
    if (problems > 0)
        status_ += "\n" + Truncate(first, 62);
}

bool HelloDemo::SelectSkin(const std::string& name)
{
    if (!ScreenTheme_IsRegistered(name))
    {
        LOG_ERROR("no skin or theme named \"%s\"", name.c_str());
        return false;
    }
    SetActiveScreenTheme(name);
    activeName_ = name;
    startupLook_ = false;   // a chosen skin is drawn exactly as its file says
    return true;
}

void HelloDemo::ResetToStartupSkin()
{
    SetActiveScreenTheme(startName_);
    activeName_ = startName_;
    startupLook_ = startupLookAtStart_;
}

bool HelloDemo::SamplesLoadedClean(std::string* why)
{
    auto fail = [why](const std::string& text) { if (why) *why = text; return false; };
    for (const char* name : kSampleSkins)
        if (!ScreenTheme_IsRegistered(name))
            return fail(std::string("the sample skin \"") + name + "\" is not registered");
    if (!loadMessages_.empty())
    {
        const UISkinMessage& m = loadMessages_.front();
        return fail(std::string(m.error ? "error: " : "warning: ") + m.file + ": " + m.field + " " + m.text);
    }
    if (std::find(skinNames_.begin(), skinNames_.end(), "sample-art") == skinNames_.end())
        return fail("sample-art is not in the drop-down list");
    return true;
}

bool HelloDemo::SwitchRoundTrips(std::string* why)
{
    auto fail = [why](const std::string& text) { if (why) *why = text; return false; };
    for (const char* name : kSampleSkins)
    {
        if (!SelectSkin(name))
            return fail(std::string("cannot switch to ") + name);
        const ScreenTheme first = g_screenTheme;
        if (first.name != name)
            return fail(std::string("switching to ") + name + " gave the theme " + first.name);
        if (!SelectSkin("windows-light") || !SelectSkin(name))
            return fail(std::string("cannot switch away from and back to ") + name);
        const std::string difference = ScreenTheme_FirstDifference(first, g_screenTheme, 0.f);
        if (!difference.empty())
            return fail(std::string(name) + " differs after switching away and back: " + difference);
    }
    ResetToStartupSkin();
    return true;
}

bool HelloDemo::BadFileIsHarmless(std::string* why)
{
    namespace fs = std::filesystem;
    auto fail = [why](const std::string& text) { if (why) *why = text; return false; };
    std::error_code ec;
    const fs::path dir = ScratchDir() / "bad";
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    {
        std::ofstream bad(dir / "a-bad.skin.json", std::ios::binary);
        bad << "{ \"skin\": 1, \"name\": \"hello-bad\", \"style\": { \"button.noSuchField\": 1 } }\n";
        std::ofstream good(dir / "b-good.skin.json", std::ios::binary);
        good << "{ \"skin\": 1, \"name\": \"hello-good\", \"style\": { \"row.height\": 30 } }\n";
    }
    UISkinMessages messages;
    const int loaded = UISkin_LoadFolder(dir.generic_u8string(), &messages);
    fs::remove_all(dir, ec);
    int errors = 0;
    for (const UISkinMessage& m : messages)
        if (m.error && m.file.find("a-bad.skin.json") != std::string::npos && m.field == "button.noSuchField")
            ++errors;
    if (loaded != 1 || errors != 1)
        return fail("loaded " + std::to_string(loaded) + " file(s) with " + std::to_string(errors) +
                    " error(s) naming the bad field, expected 1 and 1");
    if (ScreenTheme_IsRegistered("hello-bad") || !ScreenTheme_IsRegistered("hello-good"))
        return fail("the bad skin registered or the good one did not");
    for (const char* name : kSampleSkins)
        if (!ScreenTheme_IsRegistered(name))
            return fail(std::string("the sample skin ") + name + " is gone");
    return true;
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
    // A skin chosen in the drop-down last frame takes effect before this frame is built.
    if (!pendingSkin_.empty())
    {
        SelectSkin(pendingSkin_);
        pendingSkin_.clear();
    }

    // Maps the client-pixel pointer into the canvas and drains the text and key queues.
    input_.BeginFrame(false, canvasW, canvasH);
    ui_.SetCanvasSize(Vec2(static_cast<float>(canvasW), static_cast<float>(canvasH)));
    ui_.Begin(dt);

    if (startupLook_)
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
        // After a skin was chosen in the drop-down there is no such exception.
        if (startupLook_)
            g_screenTheme.buttonSkin.enabled = atlasLoaded_;
        if (ui_.Button("Skinned button"))
            ++clicks_;
        rects_.skinned = ui_.LastItemRect();
        if (startupLook_)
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

    // The skin switcher: its own window at the right, so the first window is the same in
    // every skin. It is left out of a --shot run (see README.md).
    skinListOpen_ = false;
    if (showSwitcher_)
    {
        const float width = 400.f;
        const float x = (std::max)(24.f, static_cast<float>(canvasW) - width - 24.f);
        if (ui_.BeginWindow("Skins", Rect2D(x, 24.f, width, 200.f), UIWindow_Movable | UIWindow_NoSavedLayout))
        {
            const UIId comboId = ui_.GetId("Skin");
            ui_.Label("Pick a skin. F5 reloads edited skin files.");
            int index = -1;
            for (size_t i = 0; i < skinNames_.size(); ++i)
                if (skinNames_[i] == activeName_)
                    index = static_cast<int>(i);
            if (ui_.Combo("Skin", index, skinNames_) && index >= 0 && index < static_cast<int>(skinNames_.size()))
                pendingSkin_ = skinNames_[static_cast<size_t>(index)];
            rects_.skinCombo = ui_.LastItemRect();
            skinListOpen_ = ui_.IsPopupOpen(comboId);
            const size_t eol = status_.find('\n');
            ui_.Label(status_.substr(0, eol).c_str());
            if (eol != std::string::npos)
                ui_.Label(status_.substr(eol + 1).c_str());
        }
        ui_.EndWindow();
    }
    ui_.End();
}
