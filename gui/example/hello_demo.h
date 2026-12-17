// SPDX-License-Identifier: MIT
// hello_demo.h - the widgets hello_gui shows. The same code runs on both
// backends: it knows nothing about OpenGL or Vulkan, only about the gui module.
#pragma once

#include <string>
#include <vector>

#include "MathUtils.h"
#include "rect2d.h"
#include "screen_theme.h"
#include "ui_atlas_cache.h"
#include "ui_context.h"
#include "ui_input.h"
#include "ui_skin_file.h"
#include "winfont.h"
#include "winfont_textbox.h"

class HelloDemo
{
public:
    struct Options
    {
        std::string fontPath;     // a TrueType file
        std::string skinFolder;   // the folder of *.skin.json files (beside the atlas, in "skins");
                                  // empty or missing: the demo runs with plain buttons
        std::string startSkin;    // a skin or theme to start with (--skin=); empty: hello-skin
        bool        showSwitcher = true;   // draw the "Skins" window (the --shot run leaves it out)
        bool        openModal = false;
        std::string uiScale = "monitor";   // --ui-scale=: monitor, fit, or a number (1.5 = 150%)
        bool        moreWidgets = false;   // --widgets: start with the "More widgets" window and the main menu bar
        std::string textLook = "smooth";   // --text=: a name of TextLooks()
        bool        borderEditor = false;  // --border-editor (test only): draw the style editor's skin art panel
    };

    ~HelloDemo();

    // The graphics backend must already have installed winfont's default font
    // backend (winfont::UseGL or UseVK). The texture backend belongs to the
    // graphics backend in use and must outlive this object's Shutdown. Returns
    // false (after one log line) when the fonts cannot be built. A missing atlas
    // is not fatal: one error line, then the demo draws its skinned button in
    // plain colours.
    bool Init(UITextureBackend* textures, const Options& options, const char* backendName);

    // Atlas, then fonts: both need the device or context still alive.
    void Shutdown();

    // ---- UI scale and text ----
    // Call once per loop, outside a frame, before the backend's BeginFrame: works out the
    // UI scale (real pixels per UI pixel) for this client size and monitor scale, and bakes
    // the fonts again at that scale when it changed, so a glyph is always rasterised at the
    // size it has on the screen. While "fit window" follows a window being dragged the bake
    // waits until the size has been still for a moment. Returns the UI scale.
    float UpdateScale(int clientW, int clientH, float monitorScale, float dt);
    // What a choice in the "UI scale" / "Text" lists does. False, and no change, for a
    // word that is none of the choices. Scales are kept to 0.5 .. 4.
    bool SetScaleChoice(const std::string& choice);
    bool SetTextLook(const std::string& look);
    // Ctrl+Plus and Ctrl+Minus (direction 1, -1) step through the fixed scales; Ctrl+0
    // (direction 0) goes back to the monitor's scale.
    void StepScale(int direction);
    float UiScale() const { return uiScale_; }
    int   FontBakes() const { return fontBakes_; }
    // The size the design fits at 100%; "fit window" scales it to the client area.
    static constexpr int kDesignW = 960, kDesignH = 540;

    // Reads the input sample, runs one frame of widgets. canvasW and canvasH
    // are the canvas size in UI pixels (the client size divided by the UI scale).
    void Build(int canvasW, int canvasH, float dt);

    // Re-reads every skin file that changed on disk (the F5 key does this), logs how
    // many skins were reloaded and shows any problem in the status line. The skin in
    // use stays in use. Returns the number of skins reloaded.
    int ReloadSkins();

    // The skin list. SkinNames() is what the "Skin" drop-down shows: the three built-in
    // themes, then every skin of the folder that registered. SelectSkin is what a choice
    // in the drop-down does (SetActiveScreenTheme, and from then on every widget is drawn
    // as the skin says); it returns false, and changes nothing, for an unknown name.
    // ResetToStartupSkin puts back the start-up look, in which only the one "Skinned
    // button" is drawn with art. ActiveSkin is the name in use.
    const std::vector<std::string>& SkinNames() const { return skinNames_; }
    bool SelectSkin(const std::string& name);
    void ResetToStartupSkin();
    const std::string& ActiveSkin() const { return activeName_; }
    // What loading the folder said (errors and warnings), and the status line text.
    const UISkinMessages& SkinMessages() const { return loadMessages_; }
    const std::string& SkinStatus() const { return status_; }

    // The self-test's checks of the skin list; each returns false and says why.
    // SamplesLoadedClean: the four sample skins are registered and loading the folder
    // gave no error and no warning. SwitchRoundTrips: switching to each skin, to another
    // and back leaves the theme equal to what the first switch gave. BadFileIsHarmless: a
    // folder with one file that has an error and one good file loads the good one, names
    // the error, and leaves the sample skins alone.
    bool SamplesLoadedClean(std::string* why);
    bool SwitchRoundTrips(std::string* why);
    bool BadFileIsHarmless(std::string* why);
    // Window art: with a skin that sets window.skin, window.titleSkin or popup.skin, the last
    // frame's draw list holds nine-slice cells of the art region the slot names (a tiled
    // window.skin has far more than nine), and none of them when the skin has no such slot.
    // WindowArtCells(region) counts the sprite cells of that region of the "hello" atlas (-1: no such region).
    int WindowArtCells(const char* region);
    // The self-test's check of the above: PrepareSkinCheck writes a scratch skin
    // (colour red), loads it, and edits the file to green; after ReloadSkins has run,
    // SkinCheckPassed says whether the theme shows green. Both clean up after themselves.
    bool PrepareSkinCheck();
    bool SkinCheckPassed();
    // The self-test's check of F5 with a folder that changes: a scratch folder is loaded,
    // then in stages 1 to 4 files are added, fixed, broken, renamed inside and deleted;
    // FolderCheckPrepare(stage) does the file changes (stage 0 also points the demo at
    // the scratch folder), the host presses F5, FolderCheckVerify(stage, &why) says what
    // the list, the skin in use and the status line show. Stage 5 puts the real folder back.
    bool FolderCheckPrepare(int stage);
    bool FolderCheckVerify(int stage, std::string* why);
    // Loads another folder of skins, as --skins= does at start-up. The names already
    // listed stay in the list while their skins are registered.
    void SetSkinFolder(const std::string& folder);

    // The style editor, which holds the border editor. F6 toggles its window. It is hosted the
    // way the guide says: skinTools on, the skins folder as the folder "Save as skin" writes
    // into, Emit once a frame while it is open and ApplyPending once a frame at the start of
    // Build. Closed by default, so a --shot picture is the same as without it.
    void ToggleStyleEditor();
    bool StyleEditorOpen() const;
    // The self-test's checks of the above. StyleEditorCheckPrepare switches to a skin without
    // art, points "Save as skin" at a scratch folder (never the skins folder) and makes one
    // edit through the editor; StyleEditorEditApplied says whether that edit has reached the
    // live theme (ApplyPending ran); StyleEditorSaveWorks saves the edited theme with the
    // editor's SaveAsSkin, loads the file and compares, then cleans up and puts the real
    // folder back.
    bool StyleEditorCheckPrepare();
    bool StyleEditorEditApplied();
    bool StyleEditorSaveWorks(std::string* why);

    UIContext&           Context() { return ui_; }
    UIFontSet&           Fonts() { return fonts_; }
    const GameTextStyles& Styles() const { return styles_; }

    bool QuitRequested() const { return quit_; }

    // For the scripted checks: drive the same path a click on the button takes,
    // and ask where the modal popup panel was drawn last frame.
    void RequestModal() { modalRequested_ = true; }
    // The flag File > Quit sets (the main loop turns it into a quit request).
    void RequestQuit() { quit_ = true; }
    bool ModalRect(Rect2D& out);

    // Files dropped on the window (the window module's OnFilesDropped).
    void NoteDrop(const std::vector<std::string>& paths);

    // Where each widget was drawn last frame, and the values the widgets edit,
    // so the input script can aim the pointer and check what a click or a key did.
    struct Rects { Rect2D open, skinned, check, name, skinCombo, scaleCombo; };
    const Rects& WidgetRects() const { return rects_; }
    bool Checked() const { return checked_; }
    const std::string& Name() const { return name_; }
    int  Clicks() const { return clicks_; }
    bool ModalOpen() const { return modalOpen_; }
    // The skin drop-down's list was open when the last frame was built.
    bool SkinListOpen() const { return skinListOpen_; }
    // The modal popup or the File menu was open when the last frame was built.
    bool AnyPopupOpen() const { return modalOpen_ || menuOpen_; }

private:
    UIInputState   input_;
    UIContext      ui_;
    UIFontSet      fonts_;
    GameTextStyles styles_;

    std::string backendName_;
    bool atlasLoaded_ = false;
    int  lastReloadCount_ = 0;
    bool initialized_ = false;
    bool quit_ = false;
    bool openModalFirst_ = false;
    bool borderEditor_ = false;
    bool modalRequested_ = false;

    // The skins.
    std::string       skinFolder_;
    std::vector<std::string> skinNames_;
    UISkinMessages    loadMessages_;      // from the start-up load of the folder
    UISkinMessages    reloadMessages_;    // from the last F5
    std::string       status_;
    std::string       startName_;         // the skin the program starts with
    std::string       activeName_;
    std::string       pendingSkin_;       // chosen in the drop-down, applied before the next frame
    bool              startupLook_ = false;   // only the one "Skinned button" uses the button art
    bool              startupLookAtStart_ = false;
    bool              showSwitcher_ = true;
    bool              skinListOpen_ = false;
    int               skinsLoaded_ = 0;
    std::vector<std::string> listProblems_;   // listed skins whose file is gone or says another name
    bool              haveTextures_ = false;
    std::string       folderCheckRealFolder_;
    std::string       editorRealFolder_;   // the skins folder, while the editor check uses a scratch one
    ScreenTheme       checkTheme_;
    // The UI scale and the text look.
    enum class ScaleMode { Monitor, FitWindow, Fixed };
    ScaleMode         scaleMode_ = ScaleMode::Monitor;
    float             fixedScale_ = 1.f;
    float             monitorScale_ = 1.f;
    float             uiScale_ = 1.f;
    float             seenScale_ = 0.f;      // the scale of the last call, and how long it has held
    float             seenFor_ = 0.f;
    int               textLook_ = 0;
    UIFontQuality     bakedQuality_;
    int               fontBakes_ = 0;
    bool              resizablePanels_ = true;
    UIFontQuality WantedQuality() const;
    void DrawViewWindow(int canvasW);
    // The "More widgets" window and the main menu bar: disabled widgets, plain, grey, coloured
    // and wrapped text, a hint, item state, a table. Off until asked for.
    bool              moreWidgets_ = false;
    bool              moreEnabled_ = true;
    float             morePosition_ = 20.f;
    int               moreDelay_ = 0;
    int               moreTrack_ = 0;
    int               moreSort_ = -1;
    bool              moreDescending_ = false;
    std::vector<int>  moreOrder_ = { 0, 1, 2, 3, 4, 5 };
    std::string       morePassword_ = "secret", moreNumber_ = "24";
    std::string       moreLanguage_;
    std::string       moreEvent_ = "nothing yet";
    void DrawMoreWidgets();
    void RefreshSkinNames(bool keepListed);
    void UpdateStatus();

    // Widget values (application data; the context keeps no copy).
    bool        checked_ = true;
    float       volume_ = 0.6f;
    std::string name_ = "type here";
    int         clicks_ = 0;
    bool        modalOpen_ = false;
    bool        menuOpen_ = false;
    Rects       rects_;
};
