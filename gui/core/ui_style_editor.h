// SPDX-License-Identifier: MIT
#pragma once
#include "screen_theme.h"
#include "rect2d.h"
#include <string>
#include <vector>
class UIContext;

class UIStyleEditor
{
public:
    static UIStyleEditor& Get();
    bool open = false;
    void SetPath(const std::string& path) { path_ = path; }
    void Activate(const ScreenTheme& defaults, ScreenTheme& screen, UITheme& colors);
    void ApplyPending(ScreenTheme& screen, UITheme& colors);
    void Emit(UIContext& context, unsigned windowFlags = 0);
    bool SetField(const std::string& name, float value);
    bool Save();
    void Revert();

    // ---- Skins ------------------------------------------------------------
    // Writes the theme being edited as a skin file (ui_skin_file.h) named `name`, based
    // on `baseName`, with the atlases of the skin the editor was started from (their
    // paths made relative to the new file). False, with `error` set, when the file
    // cannot hold the theme or the name is refused; nothing is written then. A skin
    // that was loaded from a file can be saved back to that file under its own name.
    // Into its own file (by file identity) a name that differs from the loaded name only
    // by letter case is saved under the loaded name; any other name is refused, with a
    // message to save to a new file (a loaded skin is not renamed in place).
    //
    // A file that is already there is never replaced silently: when `path` exists and
    // is not the file the skin being edited was loaded from, SaveAsSkin returns false,
    // `error` says the file exists, and the file is left untouched, unless the caller
    // passes `overwrite` = true (a second, deliberate step: the editor window's
    // "Overwrite" button). Saving a loaded skin back to its own file needs no flag.
    // Note that a save rewrites the whole file in the saved form: comments and hex
    // colours written by hand are replaced.
    bool SaveAsSkin(const std::string& path, const std::string& name, const std::string& baseName,
                    std::string* error = nullptr, bool overwrite = false);
    // True when SaveAsSkin(path, ..., overwrite = false) would refuse because the file
    // exists and is not the file the skin being edited was loaded from.
    bool WouldOverwrite(const std::string& path) const;
    // The folder "Save as skin" in the editor window writes into.
    void SetSkinFolder(const std::string& folder) { skinFolder_ = folder; }

    // Off by default. When true the editor window gets one more block of controls:
    // a skin name, "Save as skin" and a button for the skin art panel. When false the
    // window is exactly what it was before skins existed.
    bool skinTools = false;

    // The border editor: a window for one skin slot (a button, a panel, ...) that
    // draws the slot's atlas region enlarged with four draggable guide lines at the
    // borders, number fields for them, a region picker and a live nine-slice preview
    // at three sizes. Closed by default; Emit draws it when skinArtOpen is true.
    // Edits go to `theme` (Emit passes the theme being edited), so SaveAsSkin writes
    // them. Does nothing when skinArtOpen is false.
    bool skinArtOpen = false;
    void DrawSkinArtPanel(UIContext& context, ScreenTheme& theme);
    // Chooses the slot by its field-table prefix ("button.skin", "panel.skin", ...).
    bool SetSkinSlot(const std::string& slot);
    static std::vector<std::string> SkinSlotNames();

    // Where the last DrawSkinArtPanel put things, for tests and tools.
    struct SkinArtView
    {
        bool hasImage = false;           // the slot's region was drawn
        Rect2D image;                    // the enlarged region on screen
        int zoom = 1;                    // screen pixels per source pixel
        int regionWidth = 0, regionHeight = 0;
        unsigned long long borderField[4] = { 0, 0, 0, 0 };   // widget ids of the number fields, L T R B
        unsigned long long cornerScaleField = 0;
        bool nineSliceOff = false;       // the slot's nineSlice is off: the panel says its borders have no effect
        std::string message;             // why there is no image, when there is none
    };
    const SkinArtView& LastSkinArtView() const { return view_; }

private:
    ScreenTheme defaults_, edited_;
    bool pending_ = false;
    std::string path_ = "ui_theme_overrides.json";
    std::string skinFolder_ = ".";
    std::string skinName_, skinStatus_;
    // After "Save as skin" was refused because the file exists: the file the "Overwrite"
    // button would replace. Empty when no overwrite is on offer. Cleared when another skin
    // is activated or the name box points at another file.
    std::string overwritePath_;
    struct SkinTarget { std::string name, path, base; bool nameOk = false; };
    SkinTarget CurrentSkinTarget() const;
    void SaveFromEditor(bool overwrite);
    int skinSlot_ = 0;
    int dragEdge_ = -1;          // 0..3 = L T R B guide being dragged, -1 none
    float dragOffset_ = 0.f;     // pointer minus guide, along the guide's axis
    SkinArtView view_;
};
