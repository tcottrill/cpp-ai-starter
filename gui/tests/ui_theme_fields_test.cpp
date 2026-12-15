// SPDX-License-Identifier: MIT
// Native test for the one table of named theme fields (ui/ui_theme_fields.*).
// No GPU: the table only reads and writes a ScreenTheme.
#include "ui_theme_fields.h"
#include "ui_style_editor.h"

#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>

// screen_theme.cpp needs these two; the style editor is not exercised here.
UIStyleEditor& UIStyleEditor::Get() { static UIStyleEditor instance; return instance; }
void UIStyleEditor::Activate(const ScreenTheme&, ScreenTheme&, UITheme&) {}

using Json = nlohmann::json;

static int failures = 0;
static void Check(bool ok, const char* name)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}

static bool Near(const Json& color, float r, float g, float b, float a, float tolerance = 1e-4f)
{
    if (!color.is_array() || color.size() != 4) return false;
    const float want[4] = { r, g, b, a };
    for (int i = 0; i < 4; ++i)
        if (std::fabs(color[i].get<float>() - want[i]) > tolerance) return false;
    return true;
}

// Applies one bad value, expects failure, an unchanged theme and the field named.
static void ExpectError(const char* name, const Json& values, const std::string& field)
{
    ScreenTheme theme = MakeDefaultScreenTheme();
    const Json before = UIThemeFields_Dump(theme);
    std::vector<UIThemeFieldError> errors;
    const bool applied = UIThemeFields_Apply(theme, values, &errors);
    const bool named = !errors.empty() && errors[0].field == field && !errors[0].message.empty();
    Check(!applied && named && UIThemeFields_Dump(theme) == before, name);
}

int main()
{
    const auto& fields = UIThemeFields();
    Check(fields.size() > 200, "table is populated");

    std::set<std::string> names;
    bool unique = true, findable = true;
    for (const auto& field : fields)
    {
        unique = unique && names.insert(field.name).second;
        const UIThemeField* found = UIThemeField_Find(field.name);
        findable = findable && found && found->name == field.name;
    }
    Check(unique, "every field name is unique");
    Check(findable, "UIThemeField_Find finds every field");
    Check(UIThemeField_Find("no.such.field") == nullptr, "unknown name finds nothing");

    // Round trip through the table for two real themes.
    for (const ScreenTheme& original : { MakeDefaultScreenTheme(), MakeWindowsDarkScreenTheme() })
    {
        const Json dump = UIThemeFields_Dump(original);
        ScreenTheme fresh = MakeDefaultScreenTheme();
        std::vector<UIThemeFieldError> errors;
        const bool applied = UIThemeFields_Apply(fresh, dump, &errors);
        Check(applied && errors.empty(), "a dump of a theme applies cleanly");
        Check(UIThemeFields_Dump(fresh) == dump, "apply of a dump reproduces the dump");
    }

    // Diff.
    {
        const ScreenTheme base = MakeWindowsDarkScreenTheme();
        Check(UIThemeFields_Diff(base, base).empty(), "diff of a theme with itself is empty");
        ScreenTheme changed = base;
        changed.colors.row.height = 40.f;
        const Json diff = UIThemeFields_Diff(changed, base);
        Check(diff == Json::parse(R"({"row.height": 40})"), "diff names exactly the changed field");
    }

    // Colour forms.
    {
        auto readFill = [](const Json& value)
        {
            ScreenTheme theme = MakeDefaultScreenTheme();
            const bool applied = UIThemeFields_Apply(theme, Json{ { "button.normalFill", value } });
            return applied ? UIThemeField_Find("button.normalFill")->read(theme) : Json();
        };
        Check(Near(readFill("#336699"), .2f, .4f, .6f, 1.f), "#RRGGBB reads back");
        Check(Near(readFill("#336699FF"), .2f, .4f, .6f, 1.f), "#RRGGBBAA reads back");
        Check(Near(readFill("#33669980"), .2f, .4f, .6f, 128.f / 255.f), "hex alpha is alpha/255");
        Check(Near(readFill("#abcdef"), 171.f / 255.f, 205.f / 255.f, 239.f / 255.f, 1.f), "hex digits are case-insensitive");
        Check(Near(readFill("#ABCDEF"), 171.f / 255.f, 205.f / 255.f, 239.f / 255.f, 1.f), "upper-case hex digits");
        Check(Near(readFill(Json::array({ 0.2, 0.4, 0.6, 0.5 })), .2f, .4f, .6f, .5f), "array form still accepted");
    }

    // Errors leave the theme unchanged and name the field.
    ExpectError("unknown field", Json{ { "no.such.field", 1 } }, "no.such.field");
    ExpectError("number given a string", Json{ { "row.height", "tall" } }, "row.height");
    ExpectError("number out of range", Json{ { "row.height", 100000 } }, "row.height");
    ExpectError("short hex colour", Json{ { "button.normalFill", "#12" } }, "button.normalFill");
    ExpectError("bad hex digits", Json{ { "button.normalFill", "#12345G" } }, "button.normalFill");
    ExpectError("colour array of two", Json{ { "button.normalFill", Json::array({ 1, 2 }) } }, "button.normalFill");
    ExpectError("bool given a number", Json{ { "button.skin.enabled", 1 } }, "button.skin.enabled");
    ExpectError("values not an object", Json::array({ 1 }), "style");

    // All or nothing.
    {
        ScreenTheme theme = MakeDefaultScreenTheme();
        const Json before = UIThemeFields_Dump(theme);
        Json values = { { "row.height", 40 }, { "row.gap", 3 }, { "zzz.bad", 1 }, { "text.scale", 2 } };
        std::vector<UIThemeFieldError> errors;
        const bool applied = UIThemeFields_Apply(theme, values, &errors);
        Check(!applied && errors.size() == 1 && errors[0].field == "zzz.bad" && UIThemeFields_Dump(theme) == before,
            "one bad entry among good ones changes nothing");
        values.erase("zzz.bad");
        Check(UIThemeFields_Apply(theme, values) && theme.colors.row.height == 40.f && theme.colors.row.gap == 3.f &&
              theme.colors.textScale == 2.f, "the good entries apply on their own");
    }

    // The new fields write the member they name.
    {
        ScreenTheme t = MakeDefaultScreenTheme();
        const Json values = Json::parse(R"({
            "tooltip.skin.enabled": true, "tooltip.skin.atlas": "tips", "tooltip.skin.region": "tip",
            "tooltip.skin.selectedBrightness": 1.5, "tooltip.skin.border.right": 7, "tooltip.skin.contentInset": 9,
            "textField.skin.enabled": true, "textField.skin.nineSlice": true, "textField.skin.atlas": "fields",
            "textField.skin.hoverRegion": "field_hot", "textField.skin.border.left": 5,
            "button.radius": 12, "panel.radius": 6,
            "tooltip.normalFill": "#336699", "tooltip.normalBorder": [0.1, 0.2, 0.3, 0.4], "tooltip.normalText": "#FFFFFF80",
            "tooltip.maxWidth": 333,
            "layout.itemGap": 11, "layout.panelGap": 12, "layout.contentGap": 13, "layout.indent": 14,
            "scrollbar.width": 22,
            "text.sectionHeader": "#112233", "text.footer": "#445566", "text.status": "#778899",
            "textField.selectionFill": "#336699",
            "button.skin.selectedBrightness": 1.25, "scrollbar.thumbSkin.selectedBrightness": 0.5
        })");
        Check(UIThemeFields_Apply(t, values), "the new fields apply");
        Check(t.tooltipSkin.enabled && t.tooltipSkin.atlasName == "tips" && t.tooltipSkin.regionName == "tip" &&
              t.tooltipSkin.selectedBrightness == 1.5f && t.tooltipSkin.border[2] == 7 && t.tooltipSkin.contentInset == 9,
            "tooltip.skin.* write tooltipSkin");
        Check(t.textInputSkin.enabled && t.textInputSkin.isNinePatch && t.textInputSkin.atlasName == "fields" &&
              t.textInputSkin.hoverRegionName == "field_hot" && t.textInputSkin.border[0] == 5,
            "textField.skin.* write textInputSkin");
        Check(t.colors.button.cornerRadii.topLeft == 12.f && t.colors.button.cornerRadii.topRight == 12.f &&
              t.colors.button.cornerRadii.bottomRight == 12.f && t.colors.button.cornerRadii.bottomLeft == 12.f,
            "button.radius sets all four corners");
        Check(t.colors.panel.cornerRadii.topLeft == 6.f && t.colors.panel.cornerRadii.bottomLeft == 6.f,
            "panel.radius sets all four corners");
        Check(UIThemeField_Find("button.radius")->read(t) == 12 && UIThemeField_Find("panel.radius")->read(t) == 6,
            "radius reads the top-left corner");
        Check(Near(UIThemeField_Find("tooltip.normalFill")->read(t), .2f, .4f, .6f, 1.f) &&
              Near(UIThemeField_Find("tooltip.normalBorder")->read(t), .1f, .2f, .3f, .4f) &&
              Near(UIThemeField_Find("tooltip.normalText")->read(t), 1.f, 1.f, 1.f, 128.f / 255.f),
            "tooltip colours");
        Check(std::fabs(t.colors.tooltip.colors.normalFill.x - Srgb_ChannelToLinear(.2f)) < 1e-5f &&
              t.colors.tooltip.colors.normalFill.w == 1.f, "tooltip.normalFill writes the linear member");
        Check(t.colors.tooltip.maxWidth == 333.f, "tooltip.maxWidth");
        Check(t.colors.layout.itemGap == 11.f && t.colors.layout.panelGap == 12.f &&
              t.colors.layout.contentGap == 13.f && t.colors.layout.indent == 14.f, "layout gaps and indent");
        Check(t.colors.scrollbar.width == 22.f, "scrollbar.width");
        Check(std::fabs(t.colors.sectionHeaderText.x - Srgb_ChannelToLinear(17.f / 255.f)) < 1e-5f &&
              std::fabs(t.colors.footerText.x - Srgb_ChannelToLinear(68.f / 255.f)) < 1e-5f &&
              std::fabs(t.colors.statusText.x - Srgb_ChannelToLinear(119.f / 255.f)) < 1e-5f,
            "text.sectionHeader, text.footer and text.status");
        Check(std::fabs(t.colors.textInput.selectionFill.y - Srgb_ChannelToLinear(.4f)) < 1e-5f,
            "textField.selectionFill");
        Check(t.buttonSkin.selectedBrightness == 1.25f && t.scrollbarThumbSkin.selectedBrightness == .5f,
            "every skin slot has selectedBrightness");
    }

    // Every skin slot has the full set of sub-fields.
    {
        const char* slots[] = { "button.skin", "panel.skin", "slider.trackSkin", "slider.thumbSkin", "checkbox.frameSkin",
            "checkbox.checkSkin", "radio.frameSkin", "radio.dotSkin", "tabs.headSkin", "tabs.pageSkin", "dropdown.skin",
            "scrollbar.trackSkin", "scrollbar.thumbSkin", "tooltip.skin", "textField.skin" };
        const char* parts[] = { ".enabled", ".nineSlice", ".atlas", ".region", ".hoverRegion", ".pressedRegion", ".selectedRegion",
            ".brightness", ".hoverBrightness", ".pressedBrightness", ".selectedBrightness", ".contentInset",
            ".border.left", ".border.top", ".border.right", ".border.bottom", ".border" };
        bool all = true;
        for (const char* slot : slots)
            for (const char* part : parts) all = all && UIThemeField_Find(std::string(slot) + part);
        Check(all, "all 15 skin slots have all 17 sub-fields");
    }

    // Nine-slice borders: named edges, one shorthand, no old names.
    {
        ScreenTheme t = MakeDefaultScreenTheme();
        Check(UIThemeFields_Apply(t, Json{ { "button.skin.border", 12 } }) && t.buttonSkin.border[0] == 12 &&
              t.buttonSkin.border[1] == 12 && t.buttonSkin.border[2] == 12 && t.buttonSkin.border[3] == 12,
            "button.skin.border sets all four");
        Check(UIThemeFields_Apply(t, Json{ { "button.skin.border.top", 5 } }) && t.buttonSkin.border[0] == 12 &&
              t.buttonSkin.border[1] == 5 && t.buttonSkin.border[2] == 12 && t.buttonSkin.border[3] == 12,
            "button.skin.border.top sets only border[1]");
        Check(UIThemeField_Find("button.skin.border")->read(t) == 12, "shorthand reads the left border");
        const Json dump = UIThemeFields_Dump(t);
        Check(!dump.contains("button.skin.border") && dump["button.skin.border.bottom"] == 12 &&
              !UIThemeFields_Diff(t, MakeDefaultScreenTheme()).contains("button.skin.border"),
            "dump and diff leave out the shorthand");
        ExpectError("old border0 name is unknown", Json{ { "button.skin.border0", 3 } }, "button.skin.border0");
    }

    std::printf("UI theme fields tests: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
