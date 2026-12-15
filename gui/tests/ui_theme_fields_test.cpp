// SPDX-License-Identifier: MIT
// Native test for the one table of named theme fields (ui/ui_theme_fields.*).
// No GPU: the table only reads and writes a ScreenTheme.
#include "ui_theme_fields.h"
#include "ui_style_editor.h"

#include <cmath>
#include <cstdio>
#include <functional>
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

// ---- One change per member of ScreenTheme ---------------------------------------
//
// The list below names every data member of ScreenTheme, UITheme (and the structs inside
// it) and UIChromeSkin except ScreenTheme::name, and says how to change it. It is written
// out from the structs on purpose, separately from the field table and from
// ScreenTheme_FirstDifference: a new member must be added here as well, or the tests that
// use the list do not see it. Each change is a distinct, small, in-range amount, so a theme
// with all of them applied has an unusual value in every member (every corner radius, edge
// size and colour channel different from its neighbours).
struct Mutation
{
    std::string path;                          // what ScreenTheme_FirstDifference must report
    std::function<void(ScreenTheme&)> apply;   // changes exactly that member
};

static float& Channel(Vec4& v, int i) { return i == 0 ? v.x : i == 1 ? v.y : i == 2 ? v.z : v.w; }
static const char* const kChannelNames[4] = { ".x", ".y", ".z", ".w" };
static float Delta(size_t k) { return 0.01f + 0.003f * (float)(k % 17); }

static Vec4 UIColorSet::* const kSetMembers[18] = {
    &UIColorSet::normalFill, &UIColorSet::hoveredFill, &UIColorSet::pressedFill, &UIColorSet::selectedFill, &UIColorSet::disabledFill, &UIColorSet::capturingFill,
    &UIColorSet::normalBorder, &UIColorSet::hoveredBorder, &UIColorSet::pressedBorder, &UIColorSet::selectedBorder, &UIColorSet::disabledBorder, &UIColorSet::capturingBorder,
    &UIColorSet::normalText, &UIColorSet::hoveredText, &UIColorSet::pressedText, &UIColorSet::selectedText, &UIColorSet::disabledText, &UIColorSet::capturingText };
static const char* const kSetNames[18] = { "normalFill", "hoveredFill", "pressedFill", "selectedFill", "disabledFill", "capturingFill",
    "normalBorder", "hoveredBorder", "pressedBorder", "selectedBorder", "disabledBorder", "capturingBorder",
    "normalText", "hoveredText", "pressedText", "selectedText", "disabledText", "capturingText" };

static UIChromeSkin ScreenTheme::* const kSlots[18] = { &ScreenTheme::buttonSkin, &ScreenTheme::panelSkin, &ScreenTheme::sliderTrackSkin,
    &ScreenTheme::sliderThumbSkin, &ScreenTheme::checkboxFrameSkin, &ScreenTheme::checkboxCheckSkin, &ScreenTheme::radioFrameSkin,
    &ScreenTheme::radioDotSkin, &ScreenTheme::tabHeadSkin, &ScreenTheme::tabPageSkin, &ScreenTheme::tooltipSkin, &ScreenTheme::textInputSkin,
    &ScreenTheme::optionButtonSkin, &ScreenTheme::scrollbarTrackSkin, &ScreenTheme::scrollbarThumbSkin,
    &ScreenTheme::windowSkin, &ScreenTheme::windowTitleSkin, &ScreenTheme::popupSkin };
static const char* const kSlotNames[18] = { "buttonSkin", "panelSkin", "sliderTrackSkin", "sliderThumbSkin", "checkboxFrameSkin", "checkboxCheckSkin",
    "radioFrameSkin", "radioDotSkin", "tabHeadSkin", "tabPageSkin", "tooltipSkin", "textInputSkin", "optionButtonSkin", "scrollbarTrackSkin", "scrollbarThumbSkin",
    "windowSkin", "windowTitleSkin", "popupSkin" };

static std::vector<Mutation> AllMutations()
{
    std::vector<Mutation> m;
    auto change = [](Vec4& v, int c, size_t k) { float& x = Channel(v, c); x += x > .5f ? -Delta(k) : Delta(k); };
#define MF(expr) do { const size_t k = m.size(); m.push_back({ #expr, [k](ScreenTheme& t) { t.expr += Delta(k); } }); } while (0)
#define MB(expr) m.push_back({ #expr, [](ScreenTheme& t) { t.expr = !t.expr; } })
#define MV(expr) for (int c = 0; c < 4; ++c) { const size_t k = m.size(); m.push_back({ std::string(#expr) + kChannelNames[c], [=](ScreenTheme& t) { change(t.expr, c, k); } }); }
#define MSET(expr) for (int s = 0; s < 18; ++s) for (int c = 0; c < 4; ++c) { const size_t k = m.size(); \
        m.push_back({ std::string(#expr ".") + kSetNames[s] + kChannelNames[c], [=](ScreenTheme& t) { change(t.expr.*kSetMembers[s], c, k); } }); }
#define MEDGES(expr) MF(expr.left); MF(expr.top); MF(expr.right); MF(expr.bottom)
#define MCORNERS(expr) MF(expr.topLeft); MF(expr.topRight); MF(expr.bottomRight); MF(expr.bottomLeft)

    MF(colors.textScale);
    MV(colors.textInput.selectionFill);

    MSET(colors.panel.colors);
    MF(colors.panel.borderThickness); MF(colors.panel.titleBarBorderThickness); MF(colors.panel.separatorThickness);
    MEDGES(colors.panel.outerPadding); MEDGES(colors.panel.innerPadding); MCORNERS(colors.panel.cornerRadii);
    MF(colors.panel.titleHeight); MF(colors.panel.footerHeight); MF(colors.panel.sectionHeaderExtraHeight);

    MSET(colors.row.colors);
    MF(colors.row.height); MF(colors.row.gap); MF(colors.row.labelFraction); MF(colors.row.columnGap);
    MF(colors.row.borderThickness); MF(colors.row.highlightInset);

    MSET(colors.button.colors);
    MF(colors.button.width); MF(colors.button.height); MF(colors.button.gap); MF(colors.button.borderThickness);
    MEDGES(colors.button.padding); MCORNERS(colors.button.cornerRadii);

    MSET(colors.scrollbar.trackColors); MSET(colors.scrollbar.thumbColors);
    MF(colors.scrollbar.width); MF(colors.scrollbar.minThumbHeight); MF(colors.scrollbar.maxThumbHeight);
    MF(colors.scrollbar.fixedThumbWidth); MF(colors.scrollbar.fixedThumbHeight); MF(colors.scrollbar.fixedTrackHeight);
    MF(colors.scrollbar.thumbCenterInset); MF(colors.scrollbar.borderThickness); MF(colors.scrollbar.thumbInset);
    MB(colors.scrollbar.showWhenNotNeeded);

    MSET(colors.tooltip.colors);
    MF(colors.tooltip.borderThickness); MEDGES(colors.tooltip.padding); MF(colors.tooltip.maxWidth);

    MV(colors.overlay.modalDimColor); MV(colors.overlay.floatingFill);

    MF(colors.animation.capturePulseSpeed); MF(colors.animation.hoverFadeSpeed); MF(colors.animation.selectionFadeSpeed);

    MF(colors.layout.panelGap); MF(colors.layout.itemGap); MF(colors.layout.contentGap); MF(colors.layout.indent);
    MF(colors.layout.minPanelWidth); MF(colors.layout.minPanelHeight); MF(colors.layout.minButtonWidth); MF(colors.layout.minButtonHeight);

    MV(colors.titleBarFill); MV(colors.titleText); MV(colors.bodyText); MV(colors.valueText); MV(colors.sectionHeaderText);
    MV(colors.footerText); MV(colors.statusText); MV(colors.disabledText); MV(colors.separatorColor);

    MF(sliderTrackHeight); MF(sliderThumbWidth); MF(sliderThumbHeight); MF(sliderThumbCenterInset);

    for (int s = 0; s < 18; ++s)
    {
        const std::string slot = kSlotNames[s];
        auto edit = [s](ScreenTheme& t) -> UIChromeSkin& { return t.*kSlots[s]; };
        auto add = [&](const std::string& member, std::function<void(UIChromeSkin&, size_t)> how)
        {
            const size_t k = m.size();
            m.push_back({ slot + "." + member, [=](ScreenTheme& t) { how(edit(t), k); } });
        };
        add("enabled", [](UIChromeSkin& u, size_t) { u.enabled = !u.enabled; });
        add("atlasName", [](UIChromeSkin& u, size_t k) { u.atlasName += "atlas" + std::to_string(k); });
        add("regionName", [](UIChromeSkin& u, size_t k) { u.regionName += "region" + std::to_string(k); });
        add("hoverRegionName", [](UIChromeSkin& u, size_t k) { u.hoverRegionName += "hover" + std::to_string(k); });
        add("pressedRegionName", [](UIChromeSkin& u, size_t k) { u.pressedRegionName += "pressed" + std::to_string(k); });
        add("selectedRegionName", [](UIChromeSkin& u, size_t k) { u.selectedRegionName += "selected" + std::to_string(k); });
        add("normalBrightness", [](UIChromeSkin& u, size_t k) { u.normalBrightness += Delta(k); });
        add("hoverBrightness", [](UIChromeSkin& u, size_t k) { u.hoverBrightness += Delta(k); });
        add("pressedBrightness", [](UIChromeSkin& u, size_t k) { u.pressedBrightness += Delta(k); });
        add("selectedBrightness", [](UIChromeSkin& u, size_t k) { u.selectedBrightness += Delta(k); });
        add("isNinePatch", [](UIChromeSkin& u, size_t) { u.isNinePatch = !u.isNinePatch; });
        add("tile", [](UIChromeSkin& u, size_t) { u.tile = !u.tile; });
        add("border[0]", [](UIChromeSkin& u, size_t k) { u.border[0] += 1 + (int)(k % 7); });
        add("border[1]", [](UIChromeSkin& u, size_t k) { u.border[1] += 1 + (int)(k % 7); });
        add("border[2]", [](UIChromeSkin& u, size_t k) { u.border[2] += 1 + (int)(k % 7); });
        add("border[3]", [](UIChromeSkin& u, size_t k) { u.border[3] += 1 + (int)(k % 7); });
        add("cornerScale", [](UIChromeSkin& u, size_t k) { u.cornerScale += Delta(k); });
        add("contentInset", [](UIChromeSkin& u, size_t k) { u.contentInset += 1 + (int)(k % 11); });
        add("rotation", [](UIChromeSkin& u, size_t k) { u.rotation = (UIDrawRotation)((1 + (int)(k % 3)) & 3); });
    }
#undef MF
#undef MB
#undef MV
#undef MSET
#undef MEDGES
#undef MCORNERS
    return m;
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
            "scrollbar.trackSkin", "scrollbar.thumbSkin", "tooltip.skin", "textField.skin", "window.skin", "window.titleSkin", "popup.skin" };
        const char* parts[] = { ".enabled", ".nineSlice", ".atlas", ".region", ".hoverRegion", ".pressedRegion", ".selectedRegion",
            ".brightness", ".hoverBrightness", ".pressedBrightness", ".selectedBrightness", ".contentInset",
            ".border.left", ".border.top", ".border.right", ".border.bottom", ".border", ".cornerScale", ".tile" };
        bool all = true;
        for (const char* slot : slots)
            for (const char* part : parts) all = all && UIThemeField_Find(std::string(slot) + part);
        Check(all, "all 18 skin slots have all 19 sub-fields");
    }

    // Tile: a bool, default false, in every skin slot.
    {
        ScreenTheme t = MakeDefaultScreenTheme();
        Check(!t.buttonSkin.tile && !t.tooltipSkin.tile, "tile defaults to false");
        Check(UIThemeFields_Apply(t, Json{ { "button.skin.tile", true } }) && t.buttonSkin.tile && !t.panelSkin.tile, "tile is read from a skin file");
        std::vector<UIThemeFieldError> errors;
        Check(!UIThemeFields_Apply(t, Json{ { "panel.skin.tile", 1 } }, &errors) && !errors.empty() && errors[0].field == "panel.skin.tile", "tile must be a bool");
        Check(UIThemeFields_Dump(t)["button.skin.tile"] == true, "tile is part of the dump");
    }

    // Corner scale: a number 0..4, default 0, in every skin slot.
    {
        ScreenTheme t = MakeDefaultScreenTheme();
        Check(t.buttonSkin.cornerScale == 0.f && t.textInputSkin.cornerScale == 0.f, "cornerScale defaults to 0");
        Check(UIThemeFields_Apply(t, Json{ { "button.skin.cornerScale", 1.5 }, { "tooltip.skin.cornerScale", 4 } }) &&
              t.buttonSkin.cornerScale == 1.5f && t.tooltipSkin.cornerScale == 4.f && t.panelSkin.cornerScale == 0.f, "cornerScale is read from a skin file");
        std::vector<UIThemeFieldError> errors;
        Check(!UIThemeFields_Apply(t, Json{ { "panel.skin.cornerScale", 4.5 } }, &errors) && !errors.empty() && errors[0].field == "panel.skin.cornerScale",
              "cornerScale above 4 is an error naming the field");
        Check(!UIThemeFields_Apply(t, Json{ { "panel.skin.cornerScale", -1 } }), "a negative cornerScale is an error");
        Check(UIThemeFields_Dump(t)["button.skin.cornerScale"] == 1.5, "cornerScale is part of the dump");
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

    // ---- Member-level comparison and completeness of the table ------------------
    const auto mutations = AllMutations();
    Check(mutations.size() > 700, "the mutation list covers every member (about 800 of them)");

    // Equal themes.
    {
        ScreenTheme a = MakeDefaultScreenTheme();
        Check(ScreenTheme_FirstDifference(a, a).empty(), "a theme equals itself");
        ScreenTheme b = a;
        b.name = "another name";
        Check(ScreenTheme_FirstDifference(a, b).empty(), "the name is not compared");
        Check(ScreenTheme_FirstDifference(MakeWindowsDarkScreenTheme(), MakeWindowsDarkScreenTheme()).empty(), "two windows-dark themes are equal");
        Check(!ScreenTheme_FirstDifference(MakeWindowsDarkScreenTheme(), MakeWindowsLightScreenTheme()).empty(), "windows-dark differs from windows-light");
    }

    // One member of each kind.
    {
        const ScreenTheme base = MakeDefaultScreenTheme();
        auto first = [&](auto change, float tolerance = 0.f)
        {
            ScreenTheme t = base;
            change(t);
            return ScreenTheme_FirstDifference(t, base, tolerance);
        };
        Check(first([](ScreenTheme& t) { t.colors.row.height += 1.f; }) == "colors.row.height", "a float member is named by its path");
        Check(first([](ScreenTheme& t) { t.colors.button.colors.hoveredFill.y += .1f; }) == "colors.button.colors.hoveredFill.y",
            "a colour channel is named by its path");
        Check(first([](ScreenTheme& t) { t.buttonSkin.contentInset += 1; }) == "buttonSkin.contentInset", "an int member");
        Check(first([](ScreenTheme& t) { t.panelSkin.isNinePatch = !t.panelSkin.isNinePatch; }) == "panelSkin.isNinePatch", "a bool member");
        Check(first([](ScreenTheme& t) { t.buttonSkin.regionName = "x"; }) == "buttonSkin.regionName", "a string member");
        Check(first([](ScreenTheme& t) { t.scrollbarThumbSkin.border[2] = 9; }) == "scrollbarThumbSkin.border[2]", "a skin slot's border member");
        Check(first([](ScreenTheme& t) { t.tooltipSkin.rotation = UIDrawRotation::CW90; }) == "tooltipSkin.rotation", "a skin slot's rotation");
        Check(first([](ScreenTheme& t) { t.colors.row.colors.capturingBorder.w = .3f; }) == "colors.row.colors.capturingBorder.w", "a capturing colour");
        Check(first([](ScreenTheme& t) { t.colors.button.cornerRadii.bottomLeft = 5.f; }) == "colors.button.cornerRadii.bottomLeft", "one corner radius");
        Check(first([](ScreenTheme& t) { t.colors.panel.outerPadding.top = 5.f; }) == "colors.panel.outerPadding.top", "one edge size");
        Check(first([](ScreenTheme& t) { t.sliderThumbCenterInset = 3.f; }) == "sliderThumbCenterInset", "a ScreenTheme member");
        Check(first([](ScreenTheme& t) { t.colors.row.labelFraction += 1e-7f; }, 1e-6f).empty(), "a difference under the tolerance is equal");
        Check(first([](ScreenTheme& t) { t.colors.row.labelFraction += 1e-5f; }, 1e-6f) == "colors.row.labelFraction", "a difference over the tolerance is not");
        Check(first([](ScreenTheme& t) { t.colors.row.labelFraction += 1e-7f; }, 0.f) == "colors.row.labelFraction", "tolerance 0 means exact");
        Check(first([](ScreenTheme& t) { t.colors.row.height = std::nanf(""); }, 1e-6f) == "colors.row.height", "NaN is never equal");
    }

    // Every member is compared: each mutation of one member is found, by its own path.
    {
        const ScreenTheme base = MakeDefaultScreenTheme();
        int found = 0;
        for (const auto& m : mutations)
        {
            ScreenTheme t = base;
            m.apply(t);
            const std::string path = ScreenTheme_FirstDifference(t, base, 0.f);
            if (path == m.path) ++found;
            else std::printf("  member %s: first difference reported as '%s'\n", m.path.c_str(), path.c_str());
        }
        Check(found == (int)mutations.size(), "ScreenTheme_FirstDifference finds a change of every member");
    }

    // Completeness: every member has a field. The theme that holds a changed value in every member,
    // and the built-in themes, come back from Dump and Apply member for member.
    {
        ScreenTheme unusual = MakeDefaultScreenTheme();
        unusual.name = "unusual";
        for (const auto& m : mutations) m.apply(unusual);
        Check(!ScreenTheme_FirstDifference(unusual, MakeDefaultScreenTheme()).empty(), "the unusual theme differs from the default");

        const ScreenTheme themes[] = { MakeDefaultScreenTheme(), MakeWindowsLightScreenTheme(), MakeWindowsDarkScreenTheme(), unusual };
        const char* names[] = { "default", "windows-light", "windows-dark", "unusual (every member changed)" };
        for (int i = 0; i < 4; ++i)
        {
            ScreenTheme result = MakeDefaultScreenTheme();
            std::vector<UIThemeFieldError> errors;
            const bool applied = UIThemeFields_Apply(result, UIThemeFields_Dump(themes[i]), &errors);
            for (const auto& e : errors) std::printf("  %s: %s: %s\n", names[i], e.field.c_str(), e.message.c_str());
            const std::string difference = ScreenTheme_FirstDifference(result, themes[i], 1e-6f);
            if (!difference.empty()) std::printf("  %s: member without a field: %s\n", names[i], difference.c_str());
            Check(applied && difference.empty(), (std::string("Apply of the dump of ") + names[i] + " reproduces every member").c_str());
        }
        // Each changed member of the unusual theme reaches the dump on its own.
        int separate = 0;
        const Json dump = UIThemeFields_Dump(unusual);
        for (const auto& m : mutations)
        {
            ScreenTheme one = MakeDefaultScreenTheme();
            m.apply(one);
            ScreenTheme result = MakeDefaultScreenTheme();
            if (UIThemeFields_Apply(result, UIThemeFields_Dump(one)) && ScreenTheme_FirstDifference(result, one, 1e-6f).empty()) ++separate;
            else std::printf("  member %s does not survive Dump and Apply alone\n", m.path.c_str());
        }
        Check(separate == (int)mutations.size(), "every member survives Dump and Apply when it is the only one changed");
        Check(dump.contains("button.radius.topLeft") && dump.contains("button.radius.bottomLeft") && !dump.contains("button.radius") &&
              !dump.contains("panel.radius"), "corner radii dump per corner, not as the shorthand");
    }

    // New fields: per-corner radii, shorthand, ranges, no clamp on read.
    {
        ScreenTheme t = MakeDefaultScreenTheme();
        Check(UIThemeFields_Apply(t, Json::parse(R"({"button.radius.topLeft": 1, "button.radius.topRight": 2,
            "button.radius.bottomRight": 3, "button.radius.bottomLeft": 4})")) && t.colors.button.cornerRadii.topLeft == 1.f &&
            t.colors.button.cornerRadii.topRight == 2.f && t.colors.button.cornerRadii.bottomRight == 3.f &&
            t.colors.button.cornerRadii.bottomLeft == 4.f, "per-corner radii write their own corner");
        Check(UIThemeFields_Apply(t, Json{ { "button.radius", 9 } }) && t.colors.button.cornerRadii.bottomLeft == 9.f &&
              t.colors.button.cornerRadii.topRight == 9.f, "button.radius still writes all four");
        Check(UIThemeFields_Diff(t, MakeDefaultScreenTheme()).contains("button.radius.topLeft") &&
              !UIThemeFields_Diff(t, MakeDefaultScreenTheme()).contains("button.radius"), "diff leaves out the radius shorthand");
        Check(UIThemeFields_Apply(t, Json::parse(R"({"colors.nothing": 1})")) == false, "an unknown name is still refused");
        Check(UIThemeFields_Apply(t, Json{ { "tooltip.skin.rotation", 3 } }) && t.tooltipSkin.rotation == UIDrawRotation::CW270, "skin rotation writes");
        ExpectError("skin rotation out of range", Json{ { "tooltip.skin.rotation", 4 } }, "tooltip.skin.rotation");
        Check(UIThemeFields_Apply(t, Json{ { "button.capturingFill", "#102030" }, { "row.capturingBorder", "#102030" }, { "scrollbar.thumb.capturingText", "#102030" },
              { "tooltip.hoveredFill", "#102030" } }) && std::fabs(t.colors.button.colors.capturingFill.x - Srgb_ChannelToLinear(16.f / 255.f)) < 1e-5f &&
              std::fabs(t.colors.row.colors.capturingBorder.y - Srgb_ChannelToLinear(32.f / 255.f)) < 1e-5f &&
              std::fabs(t.colors.tooltip.colors.hoveredFill.z - Srgb_ChannelToLinear(48.f / 255.f)) < 1e-5f,
            "capturing colours and the tooltip's other state colours have fields");

        // Colour read does not clamp: a linear channel of 1.5 reads above 1 and cannot be written back.
        ScreenTheme hot = MakeDefaultScreenTheme();
        hot.colors.button.colors.normalFill = Vec4(1.5f, 0.5f, -0.25f, 0.5f);
        const Json read = UIThemeField_Find("button.normalFill")->read(hot);
        Check(read[0].get<float>() > 1.f && read[2].get<float>() < 0.f && std::fabs(read[3].get<float>() - .5f) < 1e-6f, "colour read is not clamped");
        ScreenTheme sink = MakeDefaultScreenTheme();
        Check(!UIThemeFields_Apply(sink, Json{ { "button.normalFill", read } }), "a colour channel outside 0..1 is refused on write");
        Check(UIThemeFields_LinearToSrgb(1.5f) == 1.f && UIThemeFields_LinearToSrgb(-1.f) == 0.f, "LinearToSrgb still holds its result to 0..1 for editors");
    }

    std::printf("UI theme fields tests: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
