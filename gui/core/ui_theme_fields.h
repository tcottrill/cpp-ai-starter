// SPDX-License-Identifier: MIT
#pragma once
// ui_theme_fields.h
//
// The one table of named theme fields: every value a skin file, a document
// style object or the style editor can set on a ScreenTheme, by a stable
// dotted name ("button.normalFill", "row.height", "button.skin.atlas").
//
// Values are JSON. A "number" is a JSON number inside [minimum, maximum]. A
// "color" is read as [r, g, b, a] (sRGB floats, linear alpha; the encoding of a linear
// member is not clamped, so a member outside 0..1 reads outside 0..1) and written
// from that array (every channel 0..1) or from a string "#RRGGBB" / "#RRGGBBAA"
// (case-insensitive).
//
// The table holds every data member of ScreenTheme except its name, one field each:
// "<group>.<member>" for numbers and flags, "<group>.<state>Fill|Border|Text" for the
// state colours (normal, hovered, pressed, selected, disabled, capturing), "<slot>.<member>"
// for the skin slots, ".left/.top/.right/.bottom" for edge sizes and
// ".topLeft/.topRight/.bottomRight/.bottomLeft" for corner radii.
// A "bool" is a JSON boolean and a "string" a JSON string.
//
// This header does not depend on the document model.
//
// ASCII-only comments.
#include "screen_theme.h"
#include "json.hpp"
#include <functional>
#include <string>
#include <vector>

struct UIThemeField
{
    std::string name;      // "button.normalFill"
    std::string type;      // "number" | "color" | "bool" | "string"
    float minimum = 0, maximum = 1;   // numbers only
    std::function<nlohmann::json(const ScreenTheme&)> read;
    std::function<void(ScreenTheme&, const nlohmann::json&)> write;
    bool shorthand = false;   // sets several members at once; left out of Dump and Diff
};

struct UIThemeFieldError { std::string field; std::string message; };

const std::vector<UIThemeField>& UIThemeFields();
const UIThemeField* UIThemeField_Find(const std::string& name);

// Applies every entry of `values` (an object: field name -> value) to `theme`.
// All or nothing: on any error `theme` is unchanged and false is returned.
// `values` that is not an object is the error {"style", "Expected style object"}.
bool UIThemeFields_Apply(ScreenTheme& theme, const nlohmann::json& values,
                         std::vector<UIThemeFieldError>* errors = nullptr);

// Object of every field whose value in `theme` differs from `base`.
nlohmann::json UIThemeFields_Diff(const ScreenTheme& theme, const ScreenTheme& base);

// Object of every field of `theme`. Shorthand fields (for example "button.radius",
// "<slot>.border") are left out, as in Diff.
nlohmann::json UIThemeFields_Dump(const ScreenTheme& theme);

// The first member in which `a` and `b` differ, as a path ("colors.button.colors.hoveredFill.y",
// "buttonSkin.regionName", "tooltipSkin.border[2]"), or "" when they are equal. Every data
// member of ScreenTheme, UITheme and the structs inside it, and UIChromeSkin, is compared
// directly (raw members, linear colours, not through a field's read), except ScreenTheme::name.
// Numbers are equal when they differ by no more than `tolerance`; NaN is never equal.
//
// A new member of ScreenTheme, UITheme, UIPanelTheme, UIRowTheme, UIButtonTheme,
// UIScrollbarTheme, UITooltipTheme, UIOverlayTheme, UIAnimationTheme, UILayoutTheme,
// UIColorSet, UIEdgeSizes, UICornerRadii or UIChromeSkin must be added to BOTH the field
// table (ui_theme_fields.cpp) and this function, or a skin file cannot hold it. The
// size checks at the top of ui_theme_fields.cpp stop the build when a member is added to
// a struct that holds only numbers; the tests that Dump and Apply a theme with every
// member changed catch the rest.
std::string ScreenTheme_FirstDifference(const ScreenTheme& a, const ScreenTheme& b, float tolerance = 0.0f);

// sRGB encoding of one linear colour channel (the inverse of what a colour
// field's write does), for tools that edit linear channels through the table.
float UIThemeFields_LinearToSrgb(float linear);
