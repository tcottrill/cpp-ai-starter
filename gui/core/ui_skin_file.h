// SPDX-License-Identifier: MIT
#pragma once
// ui_skin_file.h
//
// Skin files: a skin is a JSON file (plus an atlas image when it has art) that a
// program loads by name, with no C++ per skin. Loading registers the skin as a
// ScreenTheme under its name (RegisterScreenThemeValue), so SetActiveScreenTheme
// and MakeScreenThemeByName find it like any built-in theme.
//
// File format, version 1 (files are named *.skin.json; comments are allowed):
//
//   {
//     "skin": 1,                          required; the format version
//     "name": "kenney",                   required; the name it registers under
//     "base": "default",                  optional, default "default"
//     "atlases": [                        optional
//       { "name": "kenney_ui", "image": "kenny_ui.png", "regions": "kenny_ui.json", "filter": "linear" }
//     ],
//     "style": { "button.skin.enabled": true, "row.height": 34, "button.normalText": "#FFFFFF" }
//   }
//
// "style" holds named fields from ui_theme_fields.h (UISkin_FieldReference lists
// them). Colours are written "#RRGGBB", "#RRGGBBAA" or [r, g, b, a] sRGB floats.
// Only what differs from the base needs to be written. An unknown top-level key,
// an unknown or mistyped style field, an out-of-range number, a bad colour, a
// missing name or another format version is an error naming the file and, where
// there is one, the field. A file with an error registers nothing and changes
// nothing: a skin already loaded under that name keeps its values. Other files
// still load.
//
// Base. The base must be registered when the skin loads (a built-in theme, a skin
// loaded earlier, or, in LoadFolder, another file of the same folder: bases load
// before the skins that name them, whatever the file order). A base that cannot be
// found, a skin that names itself, and a cycle of bases are errors naming the
// skins. A skin cannot take the name of a built-in theme, and a name already
// loaded from another file is refused.
//
// Atlases. "image" and "regions" are relative to the folder of the skin file. They
// are made absolute and passed to UIAtlas_Register with the atlas cache's global
// path prefix (UIAtlas_SetPath) set to "" for the duration of the call and put
// back on every way out of it (a scope guard, so also when the texture backend
// throws): the prefix belongs to the host's own atlases and is never applied to
// a skin's. An atlas name already registered by a skin with the same
// image, regions and filter is left alone (two skins may share one atlas); the
// same name with different files is an error naming both skin files. A missing
// image or regions file, or an atlas that does not register, is a warning: the
// skin still registers and the widget falls back to colour-drawn chrome. After
// loading, every enabled skin slot is checked: an atlas that is not registered or
// a region that is not in it is a warning naming the slot, atlas and region.
//
// Start-up order. Registering an atlas needs a texture backend
// (UIAtlas_SetTextureBackend). When none is installed as a skin with atlases loads,
// the skin registers anyway and its atlases are queued, with one warning that says
// so. The queue is registered, in order, by the next UISkin_LoadFile,
// UISkin_LoadFolder or UISkin_ReloadChanged call made with a backend installed, or
// when the host calls UISkin_RegisterPendingAtlases(). The slot checks of such a
// skin run when its atlases register. A skin's art is therefore never lost
// silently: it is either registered, queued, or named in a warning. The atlas path
// prefix needs no ordering, because skins do not use it.
//
// Saving. UISkin_SaveFile writes a theme as a skin file. Numbers are written
// with the fewest digits that read back as the same float (at most 9 significant
// digits), and colours as the [r, g, b, a] float array, not as hex: a hex string
// holds 8 bits per channel and would not reproduce an arbitrary colour. (Hex is
// for people writing a file by hand.) Every data member of the theme has a field
// (ui_theme_fields.h), so a saved skin loaded again gives a theme whose every
// member is within 1e-6 of the original (colours pass through sRGB text). Before
// anything is written the text is read back the way a load reads it, applied to
// the base theme and compared member by member (ScreenTheme_FirstDifference); a
// theme the file cannot express (a number that is not finite or outside its
// field's range, a colour channel outside 0..1) is refused with an error that
// names the field or member, and the destination file is not touched.
//
// Reload. UISkin_ReloadChanged is called by the host (there is no watcher
// thread). It compares the modification time of every loaded skin file and of
// the image and regions file of every registered atlas: an edited atlas is
// registered again (the old texture and regions are replaced) and every skin
// that uses it counts as reloaded.
// UISkin_LoadFile and UISkin_LoadFolder of a file that is already loaded act as a
// reload of it: on success the skins based on it are rebuilt and, when the active
// theme is that skin or one of them, it is re-activated; on an error the last good
// version stays.
//
// Paths. Every path string of this API is UTF-8 (std::filesystem::u8path inside),
// so a skin file or folder with any Unicode name loads on Windows whatever the
// code page. The atlas image and regions files are handed on as plain strings to
// UIAtlas_Register and the texture backend, which read them in the system's
// narrow encoding: keep atlas file names, and the folder they are in, ASCII on
// Windows. A skin's atlas paths must be relative (no drive letter, no leading
// slash, no UNC path, no device name; ".." is allowed); the loader refuses
// others, and UISkin_SaveFile refuses to write one. The program is single
// threaded as far as this API goes: call it from one thread.
//
// ASCII-only comments.
#include "screen_theme.h"
#include <string>
#include <vector>

struct UISkinMessage
{
    bool error = true;        // false: a warning (the skin still loaded)
    std::string file;         // the skin file, as given by the caller
    std::string field;        // the style field or top-level key, when there is one
    std::string text;
};
using UISkinMessages = std::vector<UISkinMessage>;

// Loads one skin file and registers it under its name. False on error (then
// nothing is registered or changed). Warnings (missing art) do not fail it. A file
// that is already loaded is reloaded (see Reload above): its dependents are rebuilt
// and the active theme re-activated.
bool UISkin_LoadFile(const std::string& path, UISkinMessages* messages = nullptr);

// Loads every *.skin.json in a folder (not recursive), bases before the skins
// that name them, whatever the file order. Returns the number registered.
int  UISkin_LoadFolder(const std::string& folder, UISkinMessages* messages = nullptr);

// Registers the atlases queued while no texture backend was installed. Returns
// the number registered; 0 when there is no backend or nothing is queued.
int  UISkin_RegisterPendingAtlases(UISkinMessages* messages = nullptr);

// Writes `theme` as a skin file: only the fields that differ from `baseName`'s
// theme, plus the atlases given. Atomic write. A skin cannot be its own base, so
// theme.name must differ from baseName. Returns false, with `error` naming the
// field or member, and writes nothing when the file would not reproduce the theme
// (see Saving above).
struct UISkinAtlasRef { std::string name, image, regions; bool nearest = false; };
bool UISkin_SaveFile(const std::string& path, const ScreenTheme& theme, const std::string& baseName,
                     const std::vector<UISkinAtlasRef>& atlases, std::string* error = nullptr);

// Re-reads every loaded skin file whose modification time changed, and rebuilds
// every skin based on one that was reloaded (from its last good file contents).
// If the active theme is among them it is re-activated. A file that now has an
// error keeps its last good version, the error is reported once, and the skin is
// not reloaded until the file changes again. A reloaded file cannot change the
// skin's name. Returns the number of skins reloaded.
int  UISkin_ReloadChanged(UISkinMessages* messages = nullptr);

// What is known about a skin that was loaded from a file: the file (as given to the
// loader), its base, and its atlases with image and regions as ABSOLUTE paths. False
// for a built-in theme or an unknown name. For tools that save an edited skin.
struct UISkinInfo { std::string name, file, base; std::vector<UISkinAtlasRef> atlases; };
bool UISkin_Info(const std::string& name, UISkinInfo& out);

// The warning text of the last time a program's own UIAtlas_Register replaced an atlas
// that a skin had registered, with other files (also logged); empty when the last
// re-registration of an atlas was no clash. For tests and tools.
const std::string& UISkin_LastAtlasClash();

// Every field name with its type, range and default-theme value, as text
// (one line each), for a person writing a skin by hand.
std::string UISkin_FieldReference();
