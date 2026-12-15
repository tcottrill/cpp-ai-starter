// SPDX-License-Identifier: MIT
// hello_demo.h - the widgets hello_gui shows. The same code runs on both
// backends: it knows nothing about OpenGL or Vulkan, only about the gui module.
#pragma once

#include <string>
#include <vector>

#include "MathUtils.h"
#include "rect2d.h"
#include "ui_atlas_cache.h"
#include "ui_context.h"
#include "ui_input.h"
#include "winfont.h"
#include "winfont_textbox.h"

class HelloDemo
{
public:
    struct Options
    {
        std::string fontPath;     // a TrueType file
        std::string skinFile;     // hello.skin.json (next to the atlas it names); empty or
                                  // missing: the demo runs with plain buttons
        bool        openModal = false;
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

    // Reads the input sample, runs one frame of widgets. canvasW and canvasH
    // are the canvas size in UI pixels (the client size here).
    void Build(int canvasW, int canvasH, float dt);

    // Re-reads every skin file that changed on disk (the F5 key does this) and logs how
    // many skins were reloaded. Returns that number.
    int ReloadSkins();
    // The self-test's check of the above: PrepareSkinCheck writes a scratch skin
    // (colour red), loads it, and edits the file to green; after ReloadSkins has run,
    // SkinCheckPassed says whether the theme shows green. Both clean up after themselves.
    bool PrepareSkinCheck();
    bool SkinCheckPassed();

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

    // Where each widget was drawn last frame, and the values the widgets edit,
    // so the input script can aim the pointer and check what a click or a key did.
    struct Rects { Rect2D open, skinned, check, name; };
    const Rects& WidgetRects() const { return rects_; }
    bool Checked() const { return checked_; }
    const std::string& Name() const { return name_; }
    int  Clicks() const { return clicks_; }
    bool ModalOpen() const { return modalOpen_; }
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
    bool modalRequested_ = false;

    // Widget values (application data; the context keeps no copy).
    bool        checked_ = true;
    float       volume_ = 0.6f;
    std::string name_ = "type here";
    int         clicks_ = 0;
    bool        modalOpen_ = false;
    bool        menuOpen_ = false;
    Rects       rects_;
};
