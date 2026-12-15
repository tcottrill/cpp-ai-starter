// SPDX-License-Identifier: MIT
#pragma once
// ui_theme_fields.h
//
// The one table of named theme fields: every value a skin file, a document
// style object or the style editor can set on a ScreenTheme, by a stable
// dotted name ("button.normalFill", "row.height", "button.skin.atlas").
//
// Values are JSON. A "number" is a JSON number inside [minimum, maximum]. A
// "color" is read as [r, g, b, a] (sRGB floats 0..1, linear alpha) and written
// from that array or from a string "#RRGGBB" / "#RRGGBBAA" (case-insensitive).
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

// Object of every field of `theme`.
nlohmann::json UIThemeFields_Dump(const ScreenTheme& theme);

// sRGB encoding of one linear colour channel (the inverse of what a colour
// field's write does), for tools that edit linear channels through the table.
float UIThemeFields_LinearToSrgb(float linear);
