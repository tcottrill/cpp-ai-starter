// SPDX-License-Identifier: MIT
// hello_demo.cpp - see hello_demo.h.
#include "hello_demo.h"

#include <algorithm>

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "screen_theme.h"
#include "sys_log.h"
#include "ui_draw.h"
#include "ui_atlas_cache.h"
#include "ui_skin_file.h"
#include "ui_style_editor.h"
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
    borderEditor_ = options.borderEditor;

    // Themes first: the built-in three. This program's own skins are files.
    RegisterAllScreenThemes();

    // The texture backend should be installed before the skin files are loaded (a skin
    // loaded earlier queues its atlases until one is). The skins and the atlas are
    // optional: when a file or the art cannot be loaded the module logs why (and the
    // status line of the Skins window says so), the other skins still load, and the
    // skinned button and the image are left out when the atlas is missing.
    showSwitcher_ = options.showSwitcher;
    skinFolder_ = options.skinFolder;
    haveTextures_ = textures != nullptr;
    UIAtlas_SetTextureBackend(textures);
    skinsLoaded_ = (haveTextures_ && !skinFolder_.empty()) ? UISkin_LoadFolder(skinFolder_, &loadMessages_) : 0;
    atlasLoaded_ = ScreenTheme_IsRegistered(kSkinThemeName) && UIAtlas_IsRegistered(kAtlasName);
    RefreshSkinNames(false);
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
    {
        // The style editor behind F6: "Save as skin" writes into the skins folder.
        UIStyleEditor& editor = UIStyleEditor::Get();
        editor.skinTools = true;
        editor.SetSkinFolder(skinFolder_);
    }
    if (borderEditor_)
    {
        // Test only (--border-editor): the style editor's skin art panel is drawn by itself, on the
        // theme in use, for a picture of the border editor. The editor window is not opened.
        UIStyleEditor& editor = UIStyleEditor::Get();
        editor.skinTools = true;
        editor.skinArtOpen = true;
        editor.SetSkinFolder(skinFolder_);
        editor.SetSkinSlot("button.skin");
    }

    // No UIFontSet::SetBackendAll needed here: the fonts use winfont's default
    // backend, which the graphics backend installed with UseGL or UseVK. (A
    // backend bound with SetBackendAll would survive baking as well.)
    fonts_.CreateAll();
    fonts_.SetYDownAll(true);   // the UI canvas is Y-down
    // How the text is baked: UIFontQuality's defaults are the tuned look. The scale is set
    // by the first UpdateScale, which knows the monitor.
    moreWidgets_ = options.moreWidgets;
    if (!SetScaleChoice(options.uiScale))
        LOG_ERROR("--ui-scale: \"%s\" is not monitor, fit or a number; following the monitor", options.uiScale.c_str());
    if (!SetTextLook(options.textLook))
        LOG_ERROR("--text: no text look named \"%s\"", options.textLook.c_str());
    bakedQuality_ = WantedQuality();
    fonts_.SetQualityAll(bakedQuality_);
    // Characters the font does not have (Japanese, symbols, ...) come from the system's fonts.
    LOG_INFO("%d fallback font(s) found", winfont::AddSystemFallbackFonts());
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
    // The skins already loaded are reloaded when their file changed (ReloadChanged); then
    // the folder is read again, which also loads files that are new and files that failed
    // before and now read well (LoadFolder treats a path it already knows as a reload).
    // The messages of that second read replace the earlier ones: the status line shows
    // the current state of the folder, not what was said at start-up.
    reloadMessages_.clear();
    lastReloadCount_ = UISkin_ReloadChanged(&reloadMessages_);
    loadMessages_.clear();
    if (haveTextures_ && !skinFolder_.empty())
        skinsLoaded_ = UISkin_LoadFolder(skinFolder_, &loadMessages_);
    LOG_INFO("skins reloaded: %d changed, %d file(s) in the folder load", lastReloadCount_, skinsLoaded_);
    RefreshSkinNames(true);
    UpdateStatus();
    return lastReloadCount_;
}

// ------------------------------------------------------------ UI scale and text
namespace
{
    struct TextLook { const char* name; const char* label; int supersample, oversample; bool snap, kerning; };
    // The first is UIFontQuality's default, written out so the list can be read as a table.
    const TextLook kTextLooks[] = {
        { "smooth", "Smooth (default)",  1, 3, false, true },
        { "medium", "Medium",            1, 2, false, true },
        { "crisp",  "Crisp",             1, 1, true,  true },
        { "old",    "Old example look",  2, 2, true,  false },
    };
    const float kFixedScales[] = { 0.75f, 1.f, 1.25f, 1.5f, 1.75f, 2.f, 2.5f, 3.f };
    constexpr float kMinScale = 0.5f, kMaxScale = 4.f;
    constexpr float kScaleSettleSeconds = 0.15f;

    std::string Percent(float scale) { return std::to_string(static_cast<int>(std::lround(scale * 100.f))) + "%"; }
}

UIFontQuality HelloDemo::WantedQuality() const
{
    const TextLook& look = kTextLooks[textLook_];
    UIFontQuality q;
    q.supersample = look.supersample;
    q.oversample = look.oversample;
    q.pixelSnap = look.snap;
    q.kerning = look.kerning;
    // Widgets draw their text at the skin's text.scale: bake for that size too.
    q.scale = uiScale_ * g_uiTheme.textScale;
    return q;
}

bool HelloDemo::SetScaleChoice(const std::string& choice)
{
    if (choice == "monitor") { scaleMode_ = ScaleMode::Monitor; return true; }
    if (choice == "fit")     { scaleMode_ = ScaleMode::FitWindow; return true; }
    char* end = nullptr;
    const float value = std::strtof(choice.c_str(), &end);
    if (choice.empty() || *end != '\0' || !std::isfinite(value) || value <= 0.f)
        return false;
    scaleMode_ = ScaleMode::Fixed;
    fixedScale_ = std::clamp(value, kMinScale, kMaxScale);
    return true;
}

bool HelloDemo::SetTextLook(const std::string& look)
{
    for (size_t i = 0; i < std::size(kTextLooks); ++i)
        if (look == kTextLooks[i].name)
        {
            textLook_ = static_cast<int>(i);
            return true;
        }
    return false;
}

void HelloDemo::StepScale(int direction)
{
    if (direction == 0)
    {
        scaleMode_ = ScaleMode::Monitor;
        return;
    }
    float next = uiScale_;
    if (direction > 0)
    {
        for (float s : kFixedScales)
            if (s > uiScale_ + 0.01f) { next = s; break; }
    }
    else
    {
        for (float s : kFixedScales)
            if (s < uiScale_ - 0.01f) next = s;
    }
    scaleMode_ = ScaleMode::Fixed;
    fixedScale_ = next;
}

float HelloDemo::UpdateScale(int clientW, int clientH, float monitorScale, float dt)
{
    if (!initialized_ || clientW <= 0 || clientH <= 0)
        return uiScale_;   // minimized: keep the scale
    monitorScale_ = monitorScale > 0.f ? monitorScale : 1.f;
    float scale = fixedScale_;
    if (scaleMode_ == ScaleMode::Monitor)
        scale = monitorScale_;
    else if (scaleMode_ == ScaleMode::FitWindow)
        scale = (std::min)(static_cast<float>(clientW) / kDesignW, static_cast<float>(clientH) / kDesignH);
    uiScale_ = std::clamp(scale, kMinScale, kMaxScale);

    const UIFontQuality want = WantedQuality();
    const bool first = seenScale_ == 0.f;
    if (std::fabs(want.scale - seenScale_) > 1e-4f)
    {
        seenScale_ = want.scale;
        seenFor_ = 0.f;
    }
    else
    {
        seenFor_ += dt;
    }
    const bool scaleDiffers = std::fabs(want.scale - bakedQuality_.scale) > 1e-4f;
    const bool lookDiffers = want.supersample != bakedQuality_.supersample || want.oversample != bakedQuality_.oversample ||
                             want.pixelSnap != bakedQuality_.pixelSnap || want.kerning != bakedQuality_.kerning;
    // A window being dragged changes the fitted scale every frame: wait for it to rest.
    const bool rested = first || scaleMode_ != ScaleMode::FitWindow || seenFor_ >= kScaleSettleSeconds;
    if (lookDiffers || (scaleDiffers && rested))
    {
        if (!fonts_.RebakeAll(want))
            LOG_ERROR("the fonts could not be baked at scale %.3f", want.scale);
        bakedQuality_ = want;   // also after a failure: one log line, not one per frame
        ++fontBakes_;
        LOG_INFO("text baked at %.3f x (UI scale %.3f, monitor %.3f), look \"%s\"", want.scale, uiScale_,
                 monitorScale_, kTextLooks[textLook_].name);
    }
    return uiScale_;
}

// The sizing and text choices, side by side to compare.
void HelloDemo::DrawViewWindow(int canvasW)
{
    const float width = 400.f;
    const float x = (std::max)(24.f, static_cast<float>(canvasW) - width - 24.f);
    const unsigned flags = UIWindow_Movable | UIWindow_NoSavedLayout | (resizablePanels_ ? UIWindow_Resizable : 0u);
    if (ui_.BeginWindow("View", Rect2D(x, 240.f, width, 290.f), flags))
    {
        std::vector<std::string> scales = { "Follow monitor (" + Percent(monitorScale_) + ")", "Fit window" };
        int index = scaleMode_ == ScaleMode::Monitor ? 0 : scaleMode_ == ScaleMode::FitWindow ? 1 : -1;
        for (size_t i = 0; i < std::size(kFixedScales); ++i)
        {
            scales.push_back(Percent(kFixedScales[i]));
            if (scaleMode_ == ScaleMode::Fixed && std::fabs(kFixedScales[i] - fixedScale_) < 0.001f)
                index = static_cast<int>(i) + 2;
        }
        // The choice takes effect in the next UpdateScale, between frames.
        if (ui_.Combo("UI scale", index, scales) && index >= 0)
        {
            if (index == 0)      scaleMode_ = ScaleMode::Monitor;
            else if (index == 1) scaleMode_ = ScaleMode::FitWindow;
            else if (index - 2 < static_cast<int>(std::size(kFixedScales)))
            {
                scaleMode_ = ScaleMode::Fixed;
                fixedScale_ = kFixedScales[index - 2];
            }
        }
        rects_.scaleCombo = ui_.LastItemRect();
        std::vector<std::string> looks;
        for (const TextLook& look : kTextLooks)
            looks.push_back(look.label);
        int lookIndex = textLook_;
        if (ui_.Combo("Text", lookIndex, looks) && lookIndex >= 0 && lookIndex < static_cast<int>(looks.size()))
            textLook_ = lookIndex;
        ui_.Checkbox("Resizable panels", resizablePanels_);
        ui_.Checkbox("More widgets", moreWidgets_);
        ui_.Label(("UI scale now " + Percent(uiScale_) + ", text baked at " + Percent(bakedQuality_.scale)).c_str());
        ui_.Label("Ctrl +  Ctrl -  change it, Ctrl 0 resets it.");
    }
    ui_.EndWindow();
}

void HelloDemo::NoteDrop(const std::vector<std::string>& paths)
{
    moreWidgets_ = true;   // its "Last event" line shows it
    moreEvent_ = std::to_string(paths.size()) + " file(s) dropped, the first: " + paths.front();
    LOG_INFO("dropped: %s", moreEvent_.c_str());
}

void HelloDemo::DrawMoreWidgets()
{
    if (ui_.BeginMainMenuBar())
    {
        if (ui_.BeginMenu("Program"))
        {
            ui_.MenuItem("Not available", "Ctrl+N", false, false);
            if (ui_.MenuItem("Quit", "Ctrl+Q"))
                quit_ = true;
            ui_.EndMenu();
        }
        if (ui_.BeginMenu("Window"))
        {
            if (ui_.MenuItem("Resizable panels", "", resizablePanels_))
                resizablePanels_ = !resizablePanels_;
            ui_.EndMenu();
        }
        ui_.EndMainMenuBar();
    }
    // The same keys as beside the menu item: a closed menu submits no items.
    if (ui_.Shortcut("Ctrl+Q"))
        quit_ = true;

    const unsigned flags = UIWindow_Movable | UIWindow_NoSavedLayout | (resizablePanels_ ? UIWindow_Resizable : 0u);
    ui_.BeginWindow("More widgets", Rect2D(230.f, 44.f, 500.f, 480.f), flags, moreWidgets_);   // with an X

    ui_.SeparatorText("Disabled");
    ui_.Checkbox("Media is open", moreEnabled_);
    ui_.BeginDisabled(!moreEnabled_);
    if (ui_.RepeatButton("-")) morePosition_ = (std::max)(0.f, morePosition_ - 1.f);   // held: again and again
    ui_.SameLine();
    if (ui_.RepeatButton("+")) morePosition_ = (std::min)(90.f, morePosition_ + 1.f);
    ui_.SameLine();
    ui_.Button("Play");
    ui_.SetItemTooltip("Plays the file");          // also shown while the button is disabled
    ui_.SameLine();
    ui_.SliderFloat("Position", morePosition_, 0.f, 90.f, "%.1f s");
    if (ui_.IsItemActivated())            moreEvent_ = "slider pressed";
    if (ui_.IsItemDeactivatedAfterEdit()) moreEvent_ = "slider released: seek now";
    ui_.EndDisabled();

    ui_.SeparatorText("Table (click a header to sort, drag its edge)");
    if (ui_.BeginTable("streams", 4, UITable_Borders | UITable_RowBackground | UITable_Resizable, 0.f, 150.f))
    {
        static const char* const rows[][4] = {
            { "0: video", "hevc", "", "Main picture" },
            { "1: audio", "truehd, 7.1", "eng", "Surround" },
            { "2: audio", "ac3", "fra", "Version fran\xC3\xA7" "aise, \xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E" },
            { "3: audio", "aac", "deu", "Commentary" },
            { "4: subtitle", "pgs", "eng", "Full" },
            { "5: subtitle", "subrip", "spa", "Forced" },
        };
        ui_.TableColumn("Track");
        ui_.TableColumn("Codec");
        ui_.TableColumn("Language");
        ui_.TableColumn("Title");
        if (ui_.TableHeaderRow(moreSort_, moreDescending_))
            std::stable_sort(moreOrder_.begin(), moreOrder_.end(), [&](int l, int r) {
                const int order = std::strcmp(rows[l][moreSort_], rows[r][moreSort_]);
                return moreDescending_ ? order > 0 : order < 0;
            });
        for (const int i : moreOrder_)
        {
            ui_.PushId(i);
            ui_.TableNextRow();
            if (ui_.TableRowSelectable("##track", moreTrack_ == i))
                moreTrack_ = i;
            if (ui_.IsItemDoubleClicked())
                moreEvent_ = std::string("double click on ") + rows[i][0];
            for (int c = 0; c < 4; ++c)
            {
                ui_.TableNextColumn();
                ui_.TextShortened(rows[i][c]);
            }
            ui_.PopId();
        }
        ui_.EndTable();
    }

    ui_.SeparatorText("Text");
    ui_.TextWrapped("Wrapped text breaks at the edge of the window. Drag the corner to see it; a name such as C:/media/a##b.mp4 is shown as it is.");
    if (ui_.TextShortened("C:/media/Films/A very long folder name that does not fit in a narrow window/The film (2026).mkv", 0.f, UIContext::Shorten::Start))
        ui_.SetItemTooltip("C:/media/Films/A very long folder name that does not fit in a narrow window/The film (2026).mkv");
    ui_.TextDisabled("Grey text");
    ui_.SameLine();
    ui_.TextColored(Vec4(1.f, .22f, .16f, 1.f), "and a warning");

    ui_.SeparatorText("Settings");
    ui_.InputTextWithHint("Audio language", "Blank: file default", moreLanguage_);
    if (ui_.IsItemSubmitted())            moreEvent_ = "Enter in the language field";
    else if (ui_.IsItemDeactivatedAfterEdit()) moreEvent_ = "language changed: save now";
    ui_.InputText("Password", morePassword_, UIField_Password);
    ui_.InputText("Whole number", moreNumber_, UIField_Integer);
    ui_.DragInt("Manual offset", moreDelay_, 1.f, -10000, 10000, "%+d ms");
    ui_.TextShortened(("Last event: " + moreEvent_).c_str());
    ui_.EndWindow();
}

void HelloDemo::ToggleStyleEditor()
{
    UIStyleEditor& editor = UIStyleEditor::Get();
    editor.open = !editor.open;
}

bool HelloDemo::StyleEditorOpen() const
{
    return UIStyleEditor::Get().open;
}

namespace
{
    const char* const kEditorCheckSkin = "sample-colours";   // a skin without art: its save needs no atlas path
    std::filesystem::path EditorCheckDir() { return ScratchDir() / "editor"; }
}

bool HelloDemo::StyleEditorCheckPrepare()
{
    namespace fs = std::filesystem;
    if (!SelectSkin(kEditorCheckSkin))
        return false;
    std::error_code ec;
    fs::remove_all(EditorCheckDir(), ec);
    fs::create_directories(EditorCheckDir(), ec);
    UIStyleEditor& editor = UIStyleEditor::Get();
    editorRealFolder_ = skinFolder_;
    editor.SetSkinFolder(EditorCheckDir().generic_u8string());
    return editor.SetField("row.height", 37.f);
}

bool HelloDemo::StyleEditorEditApplied()
{
    return g_screenTheme.colors.row.height == 37.f && g_uiTheme.row.height == 37.f;
}

bool HelloDemo::StyleEditorSaveWorks(std::string* why)
{
    namespace fs = std::filesystem;
    UIStyleEditor& editor = UIStyleEditor::Get();
    const fs::path file = EditorCheckDir() / "editor-check.skin.json";
    std::string error;
    bool ok = editor.SaveAsSkin(file.generic_u8string(), "editor-check", kEditorCheckSkin, &error);
    if (!ok)
        *why = "SaveAsSkin refused: " + error;
    else if (!fs::exists(file))
        { ok = false; *why = "no file was written"; }
    else if (!UISkin_LoadFile(file.generic_u8string()))
        { ok = false; *why = "the saved file does not load"; }
    else if (MakeScreenThemeByName("editor-check").colors.row.height != 37.f)
        { ok = false; *why = "the loaded skin does not hold the edit"; }
    editor.SetSkinFolder(editorRealFolder_);
    std::error_code ec;
    fs::remove_all(EditorCheckDir(), ec);
    ResetToStartupSkin();
    return ok;
}

void HelloDemo::SetSkinFolder(const std::string& folder)
{
    skinFolder_ = folder;
    UIStyleEditor::Get().SetSkinFolder(folder);
    reloadMessages_.clear();
    loadMessages_.clear();
    skinsLoaded_ = (haveTextures_ && !skinFolder_.empty()) ? UISkin_LoadFolder(skinFolder_, &loadMessages_) : 0;
    RefreshSkinNames(true);
    UpdateStatus();
}

// The drop-down's list: the built-in themes, then the skins that were listed before and
// are still registered (a skin whose file now has an error, was renamed inside or was
// deleted stays registered, so it stays in the list and the combo never goes blank),
// then each skin file of the folder (in file name order) whose skin is registered and is
// not listed yet. A file with an error registers nothing new; its message is in the
// status line and the log. listProblems_ gets a line for each listed skin whose file is
// gone or now says another name.
void HelloDemo::RefreshSkinNames(bool keepListed)
{
    namespace fs = std::filesystem;
    const std::vector<std::string> before = skinNames_;
    skinNames_.assign(std::begin(kBuiltInThemes), std::end(kBuiltInThemes));
    listProblems_.clear();
    auto listed = [this](const std::string& name) {
        return std::find(skinNames_.begin(), skinNames_.end(), name) != skinNames_.end();
    };
    if (keepListed)
        for (const std::string& name : before)
            if (!listed(name) && ScreenTheme_IsRegistered(name))
                skinNames_.push_back(name);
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
    std::vector<std::string> inFolder;   // the names the files of the folder say now
    for (const fs::path& file : files)
    {
        const std::string name = SkinFileName(file);
        if (name.empty())
            continue;
        inFolder.push_back(name);
        if (ScreenTheme_IsRegistered(name) && !listed(name))
            skinNames_.push_back(name);
    }
    // A listed skin the folder no longer offers under its name: say why.
    for (size_t i = std::size(kBuiltInThemes); i < skinNames_.size(); ++i)
    {
        const std::string& name = skinNames_[i];
        if (std::find(inFolder.begin(), inFolder.end(), name) != inFolder.end())
            continue;
        UISkinInfo info;
        if (!UISkin_Info(name, info))
            continue;   // not from a file (nothing to report)
        const fs::path file = fs::u8path(info.file);
        std::error_code exists;
        // Only skins that came from this folder (a name kept from another folder is not a problem here).
        if (!fs::equivalent(file.parent_path(), fs::u8path(skinFolder_), exists))
            continue;
        const std::string leaf = file.filename().generic_u8string();
        if (!fs::exists(file, exists))
            listProblems_.push_back(leaf + ": file gone, skin '" + name + "' kept as loaded");
        else if (!SkinFileName(file).empty())
            listProblems_.push_back(leaf + ": now named '" + SkinFileName(file) + "', skin '" + name +
                                    "' kept as loaded");
    }
}

void HelloDemo::UpdateStatus()
{
    namespace fs = std::filesystem;
    int problems = 0;
    std::string first;
    std::vector<std::string> seen;   // a file read by both calls of a reload says the same thing twice
    for (const UISkinMessages* list : { &loadMessages_, &reloadMessages_ })
    {
        for (const UISkinMessage& m : *list)
        {
            const std::string file = fs::u8path(m.file).filename().generic_u8string();
            const std::string text = file + ": " + (m.field.empty() ? "" : m.field + ": ") + m.text;
            if (std::find(seen.begin(), seen.end(), text) != seen.end())
                continue;
            seen.push_back(text);
            LOG_INFO("skin status: %s", text.c_str());
            ++problems;
            if (first.empty())
                first = text;
        }
    }
    for (const std::string& text : listProblems_)
    {
        LOG_INFO("skin status: %s", text.c_str());
        ++problems;
        if (first.empty())
            first = text;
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
    fs::remove(ScratchDir(), ec);   // the parent too, when nothing else is in it (fails harmlessly otherwise)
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

namespace
{
    std::filesystem::path FolderCheckDir() { return ScratchDir() / "folder"; }

    std::string FolderSkinText(const std::string& name, int rowHeight, const char* extra)
    {
        return "{ \"skin\": 1, \"name\": \"" + name + "\", \"base\": \"windows-dark\", \"style\": { \"row.height\": " +
               std::to_string(rowHeight) + extra + " } }\n";
    }

    // Writes a file and gives it a modification time that is surely different from every
    // earlier one (the loader reloads a file whose time changed).
    void WriteSkinFile(const std::filesystem::path& file, const std::string& text, int serial)
    {
        std::error_code ec;
        {
            std::ofstream out(file, std::ios::binary | std::ios::trunc);
            out << text;
        }
        std::filesystem::last_write_time(file, std::filesystem::file_time_type::clock::now() + std::chrono::seconds(30 * serial), ec);
    }

    bool Contains(const std::vector<std::string>& list, const std::string& name)
    {
        return std::find(list.begin(), list.end(), name) != list.end();
    }
}

// The scripted check of F5 with a folder of skins that changes under the program: a new
// file (the "copy a sample, change its name, press F5" workflow), a file that failed at
// start-up and was fixed, a skin file that breaks, is fixed, is renamed inside or is
// deleted. The files live in a scratch folder under the temp folder; the demo is pointed
// at it the way --skins= does and put back afterwards.
bool HelloDemo::FolderCheckPrepare(int stage)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path dir = FolderCheckDir();
    const int serial = stage + 1;
    switch (stage)
    {
    case 0:
        fs::remove_all(dir, ec);
        fs::create_directories(dir, ec);
        WriteSkinFile(dir / "one.skin.json", FolderSkinText("chk-one", 30, ""), serial);
        WriteSkinFile(dir / "two.skin.json", FolderSkinText("chk-two", 30, ", \"button.noSuchField\": 1"), serial);
        folderCheckRealFolder_ = skinFolder_;
        SetSkinFolder(dir.generic_u8string());
        return SelectSkin("chk-one") && (checkTheme_ = g_screenTheme, true);
    case 1:   // fix the bad file, and add a copy of an existing one under a new name
        WriteSkinFile(dir / "two.skin.json", FolderSkinText("chk-two", 30, ""), serial);
        WriteSkinFile(dir / "three.skin.json", FolderSkinText("chk-three", 30, ""), serial);
        return true;
    case 2:   // break the skin in use
        WriteSkinFile(dir / "one.skin.json", "{ \"skin\": 1, \"name\": \"chk-one\", ", serial);
        return true;
    case 3:   // fix it again, with a change
        WriteSkinFile(dir / "one.skin.json", FolderSkinText("chk-one", 31, ""), serial);
        return true;
    case 4:   // rename one inside, delete another
        WriteSkinFile(dir / "three.skin.json", FolderSkinText("chk-three-b", 30, ""), serial);
        fs::remove(dir / "two.skin.json", ec);
        return true;
    default:
        return false;
    }
}

bool HelloDemo::FolderCheckVerify(int stage, std::string* why)
{
    auto fail = [why](const std::string& text) { if (why) *why = text; return false; };
    const bool noProblems = status_.find("no problems") != std::string::npos;
    switch (stage)
    {
    case 0:
        if (!Contains(skinNames_, "chk-one") || Contains(skinNames_, "chk-two"))
            return fail("after the first load the list should hold chk-one and not chk-two");
        if (noProblems || status_.find("two.skin.json") == std::string::npos)
            return fail("the status line should name two.skin.json: " + status_);
        return true;
    case 1:
        if (!Contains(skinNames_, "chk-two"))
            return fail("the fixed file's skin is not in the list after F5");
        if (!Contains(skinNames_, "chk-three"))
            return fail("the new file's skin is not in the list after F5");
        if (!noProblems)
            return fail("the status line still reports a problem after the fix: " + status_);
        if (!SelectSkin("chk-three") || g_screenTheme.name != "chk-three")
            return fail("the new skin cannot be picked");
        if (!SelectSkin("chk-one"))
            return fail("cannot pick chk-one");
        checkTheme_ = g_screenTheme;
        return true;
    case 2:
    {
        if (!Contains(skinNames_, "chk-one"))
            return fail("the skin whose file broke is gone from the list");
        if (activeName_ != "chk-one" || g_screenTheme.name != "chk-one")
            return fail("the skin in use changed when its file broke");
        const std::string difference = ScreenTheme_FirstDifference(checkTheme_, g_screenTheme, 0.f);
        if (!difference.empty())
            return fail("the theme in use changed when its file broke: " + difference);
        if (noProblems || status_.find("one.skin.json") == std::string::npos)
            return fail("the status line should name one.skin.json: " + status_);
        return true;
    }
    case 3:
    {
        if (!Contains(skinNames_, "chk-one") || activeName_ != "chk-one")
            return fail("the fixed skin is not listed or not in use");
        if (!noProblems)
            return fail("the status line still reports a problem after the fix: " + status_);
        const UIThemeField* field = UIThemeField_Find("row.height");
        if (!field || ScreenTheme_IsRegistered("chk-one") == false ||
            field->read(MakeScreenThemeByName("chk-one")).get<float>() != 31.f)
            return fail("the fixed file's change (row.height 31) was not loaded");
        return true;
    }
    case 4:
    {
        if (!Contains(skinNames_, "chk-two") || !Contains(skinNames_, "chk-three"))
            return fail("a skin whose file was deleted or renamed inside left the list");
        if (!Contains(skinNames_, "chk-three-b"))
            return fail("the skin under its new name is not listed");
        if (listProblems_.size() != 2)
            return fail("the status line should say two files no longer give their skins, said " + std::to_string(listProblems_.size()));
        if (noProblems)
            return fail("the status line says no problems: " + status_);
        return true;
    }
    case 5:   // put the real folder back
    {
        std::error_code ec;
        std::filesystem::remove_all(ScratchDir() / "folder", ec);
        std::filesystem::remove(ScratchDir(), ec);   // leave no empty scratch folder behind
        SetSkinFolder(folderCheckRealFolder_);
        RefreshSkinNames(false);   // forget the scratch skins' names
        UpdateStatus();
        ResetToStartupSkin();
        if (Contains(skinNames_, "chk-one") || !Contains(skinNames_, "sample-art"))
            return fail("the list was not restored");
        return true;
    }
    default:
        return false;
    }
}

int HelloDemo::WindowArtCells(const char* region)
{
    UIAtlasRegion found;
    if (!UIAtlas_FindRegion(kAtlasName, region, found))
        return -1;
    int cells = 0;
    for (const UIDrawCommand& cmd : ui_.DrawList().Commands())
    {
        if (cmd.type != UIDrawCommandType::SpriteRect || cmd.spriteRect.texture != found.texture)
            continue;
        const Vec4& uv = cmd.spriteRect.uv;
        const float u0 = (std::min)(found.uv.x, found.uv.z), u1 = (std::max)(found.uv.x, found.uv.z);
        const float v0 = (std::min)(found.uv.y, found.uv.w), v1 = (std::max)(found.uv.y, found.uv.w);
        const float e = 1e-5f;
        if ((std::min)(uv.x, uv.z) >= u0 - e && (std::max)(uv.x, uv.z) <= u1 + e &&
            (std::min)(uv.y, uv.w) >= v0 - e && (std::max)(uv.y, uv.w) <= v1 + e)
            ++cells;
    }
    return cells;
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

    // The style editor changes its own copy of the theme; this puts a pending edit into the live one.
    UIStyleEditor::Get().ApplyPending(g_screenTheme, g_uiTheme);

    // Maps the client-pixel pointer into the canvas and drains the text and key queues.
    input_.BeginFrame(false, canvasW, canvasH);
    ui_.SetCanvasSize(Vec2(static_cast<float>(canvasW), static_cast<float>(canvasH)));
    ui_.Begin(dt);

    if (startupLook_)
        g_screenTheme.buttonSkin.enabled = false;   // plain buttons, except the one below

    const unsigned flags = UIWindow_Movable | UIWindow_NoSavedLayout | (resizablePanels_ ? UIWindow_Resizable : 0u);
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
        if (ui_.BeginWindow("Skins", Rect2D(x, 24.f, width, 200.f), flags))
        {
            const UIId comboId = ui_.GetId("Skin");
            ui_.Label("Pick a skin. F5 reloads skin files, F6 style editor.");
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
        DrawViewWindow(canvasW);
    }
    if (moreWidgets_)
        DrawMoreWidgets();
    if (borderEditor_)
        UIStyleEditor::Get().DrawSkinArtPanel(ui_, g_screenTheme);
    else
        UIStyleEditor::Get().Emit(ui_, UIWindow_NoSavedLayout);   // draws nothing while the editor is closed
    ui_.End();
}
