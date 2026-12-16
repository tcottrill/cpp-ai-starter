// SPDX-License-Identifier: MIT
#include "ui_theme_fields.h"
#include <cmath>
#include <unordered_map>

using Json = nlohmann::json;

// Tripwires for the comparison at the end of this file and for the field table: these
// structs hold only floats (and one bool), so a member added to one changes its size.
// If one of these fires, add the member to the field table AND to ScreenTheme_FirstDifference,
// then update the number. (The structs with strings are covered by the Dump/Apply tests.)
static_assert(sizeof(UIEdgeSizes) == 16 && sizeof(UICornerRadii) == 16, "UIEdgeSizes or UICornerRadii changed: update the field table and ScreenTheme_FirstDifference");
static_assert(sizeof(UIColorSet) == 18 * 16, "UIColorSet changed: update the field table and ScreenTheme_FirstDifference");
static_assert(sizeof(UIPanelTheme) == 360, "UIPanelTheme changed: update the field table and ScreenTheme_FirstDifference");
static_assert(sizeof(UIRowTheme) == 312, "UIRowTheme changed: update the field table and ScreenTheme_FirstDifference");
static_assert(sizeof(UIButtonTheme) == 336, "UIButtonTheme changed: update the field table and ScreenTheme_FirstDifference");
static_assert(sizeof(UIScrollbarTheme) == 616, "UIScrollbarTheme changed: update the field table and ScreenTheme_FirstDifference");
static_assert(sizeof(UITooltipTheme) == 312, "UITooltipTheme changed: update the field table and ScreenTheme_FirstDifference");
static_assert(sizeof(UIOverlayTheme) == 32 && sizeof(UIAnimationTheme) == 12 && sizeof(UILayoutTheme) == 32,
              "UIOverlayTheme, UIAnimationTheme or UILayoutTheme changed: update the field table and ScreenTheme_FirstDifference");
static_assert(sizeof(UITheme) == 2176, "UITheme changed: update the field table and ScreenTheme_FirstDifference");
#if defined(_MSC_VER) && defined(_WIN64) && _ITERATOR_DEBUG_LEVEL == 0
// UIChromeSkin and ScreenTheme hold std::string, so their size depends on the compiler and the
// standard library: checked on one ABI only (MSVC x64 without iterator debugging), which is enough
// for a tripwire. A new member of either must ALSO go into the field table, ScreenTheme_FirstDifference
// and the completeness test (ui_theme_fields_test.cpp), then this number is updated.
static_assert(sizeof(UIChromeSkin) == 224, "UIChromeSkin changed: add the member to the field table, ScreenTheme_FirstDifference and the completeness test, then update the number");
static_assert(sizeof(ScreenTheme) == 6256, "ScreenTheme changed: add the member to the field table, ScreenTheme_FirstDifference and the completeness test, then update the number");
#endif

namespace {

// Linear to sRGB for one colour channel. Not clamped: a member outside 0..1 reads
// outside 0..1, so that a tool or a save can see it and refuse it (the array form
// accepts only 0..1 on write). Values below the knee extend the linear segment.
float Encode(float v)
{
    return v <= .0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.f / 2.4f) - .055f;
}

// The sRGB float to write for the linear member `v`: the plain encode, unless a neighbour within
// 4 ulps decodes (with the very function a load uses) to exactly `v`. Then load(save(theme)) gives
// back the same member and a second save writes the same digits. Linear 0 and 1 are written as 0
// and 1 (the plain encode of 1 is 0.99999994). When no float decodes to `v` exactly (a value that
// is not the image of any float, from code) the plain encode is used. Neighbours are tried closest
// first, below before above.
float EncodeExact(float v)
{
    if ((v == 0.f || v == 1.f) && Srgb_ChannelToLinear(v) == v) return v;
    const float plain = Encode(v);
    if (!std::isfinite(plain) || Srgb_ChannelToLinear(plain) == v) return plain;
    float down = plain, up = plain;
    for (int step = 0; step < 4; ++step)
    {
        down = std::nextafter(down, -INFINITY);
        up = std::nextafter(up, INFINITY);
        if (Srgb_ChannelToLinear(down) == v) return down;
        if (Srgb_ChannelToLinear(up) == v) return up;
    }
    return plain;
}

int HexDigit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

// "#RRGGBB" or "#RRGGBBAA" to four floats 0..1.
bool ParseHex(const std::string& text, float out[4])
{
    if ((text.size() != 7 && text.size() != 9) || text[0] != '#') return false;
    int value[4] = { 0, 0, 0, 255 };
    const size_t bytes = (text.size() - 1) / 2;
    for (size_t i = 0; i < bytes; ++i)
    {
        const int high = HexDigit(text[1 + 2 * i]), low = HexDigit(text[2 + 2 * i]);
        if (high < 0 || low < 0) return false;
        value[i] = high * 16 + low;
    }
    for (int i = 0; i < 4; ++i) out[i] = (float)value[i] / 255.f;
    return true;
}

// A colour value as written in a file: [r, g, b, a] of numbers 0..1, or a hex
// string. Returns false when it is neither.
bool ColorFromJson(const Json& v, float out[4])
{
    if (v.is_string()) return ParseHex(v.get<std::string>(), out);
    if (!v.is_array() || v.size() != 4) return false;
    for (int i = 0; i < 4; ++i)
    {
        const Json& c = v[i];
        if (!c.is_number()) return false;
        const float f = c.get<float>();
        if (!std::isfinite(f) || f < 0.f || f > 1.f) return false;
        out[i] = f;
    }
    return true;
}

template<class T, class Access>
void Add(std::vector<UIThemeField>& out, const std::string& name, const char* type, float low, float high, Access access)
{
    out.push_back({ name, type, low, high,
        [access](const ScreenTheme& t) -> Json { return access(const_cast<ScreenTheme&>(t)); },
        [access](ScreenTheme& t, const Json& v) { access(t) = v.get<T>(); } });
}

template<class Access>
void Color(std::vector<UIThemeField>& out, const std::string& name, Access access)
{
    out.push_back({ name, "color", 0, 1,
        [access](const ScreenTheme& t) -> Json
        {
            auto v = access(const_cast<ScreenTheme&>(t));
            return Json::array({ EncodeExact(v.x), EncodeExact(v.y), EncodeExact(v.z), v.w });
        },
        [access](ScreenTheme& t, const Json& j)
        {
            float c[4];
            if (!ColorFromJson(j, c)) return;
            access(t) = SRGB(c[0], c[1], c[2], c[3]);
        } });
}

bool ValueIsValid(const UIThemeField& field, const Json& v)
{
    if (field.type == "number")
        return v.is_number() && std::isfinite(v.get<float>()) && v.get<float>() >= field.minimum && v.get<float>() <= field.maximum;
    if (field.type == "color")
    {
        float c[4];
        return ColorFromJson(v, c);
    }
    if (field.type == "bool") return v.is_boolean();
    return v.is_string();
}

const char* const kBadValue = "Unsupported property or invalid style value";

} // namespace

const std::vector<UIThemeField>& UIThemeFields()
{
    static const auto fields = []
    {
        std::vector<UIThemeField> out;
#define NUMBER(name, member, lo, hi) Add<float>(out, name, "number", lo, hi, [](ScreenTheme& t) -> float& { return t.member; })
#define COLOR(name, member) Color(out, name, [](ScreenTheme& t) -> Vec4& { return t.member; })
        // Every data member of ScreenTheme (except its name) has one field here; see the
        // note above ScreenTheme_FirstDifference in ui_theme_fields.h.
        NUMBER("text.scale", colors.textScale, .25f, 4.f);
        COLOR("text.color", colors.bodyText); COLOR("text.value", colors.valueText); COLOR("text.title", colors.titleText);
        COLOR("text.disabled", colors.disabledText); COLOR("window.titleFill", colors.titleBarFill); COLOR("separator.color", colors.separatorColor);
        COLOR("modal.dim", colors.overlay.modalDimColor);
        NUMBER("panel.border", colors.panel.borderThickness, 0, 16); NUMBER("panel.titleHeight", colors.panel.titleHeight, 16, 100);
        NUMBER("panel.titleBarBorder", colors.panel.titleBarBorderThickness, 0, 64); NUMBER("panel.separatorThickness", colors.panel.separatorThickness, 0, 64);
        NUMBER("panel.footerHeight", colors.panel.footerHeight, 0, 1000); NUMBER("panel.sectionHeaderExtraHeight", colors.panel.sectionHeaderExtraHeight, 0, 1000);
        NUMBER("button.border", colors.button.borderThickness, 0, 16);
        NUMBER("button.width", colors.button.width, 0, 4000); NUMBER("button.height", colors.button.height, 0, 4000); NUMBER("button.gap", colors.button.gap, 0, 1000);
        NUMBER("row.height", colors.row.height, 8, 200); NUMBER("row.gap", colors.row.gap, 0, 100);
        NUMBER("row.labelFraction", colors.row.labelFraction, 0, 4); NUMBER("row.columnGap", colors.row.columnGap, 0, 1000);
        NUMBER("row.border", colors.row.borderThickness, 0, 64); NUMBER("row.highlightInset", colors.row.highlightInset, 0, 200);
        NUMBER("slider.trackHeight", sliderTrackHeight, 0, 100); NUMBER("slider.thumbWidth", sliderThumbWidth, 0, 100);
        NUMBER("slider.thumbHeight", sliderThumbHeight, 0, 100); NUMBER("slider.thumbCenterInset", sliderThumbCenterInset, 0, 100);
#define EDGES(prefix, member) NUMBER(prefix ".left", member.left, 0, 200); NUMBER(prefix ".top", member.top, 0, 200); NUMBER(prefix ".right", member.right, 0, 200); NUMBER(prefix ".bottom", member.bottom, 0, 200)
        EDGES("button.padding", colors.button.padding); EDGES("panel.padding", colors.panel.innerPadding);
        EDGES("panel.outerPadding", colors.panel.outerPadding); EDGES("tooltip.padding", colors.tooltip.padding);
#undef EDGES
#define STATES(prefix, member) \
        COLOR(prefix ".normalFill", member.normalFill); COLOR(prefix ".hoveredFill", member.hoveredFill); COLOR(prefix ".pressedFill", member.pressedFill); COLOR(prefix ".selectedFill", member.selectedFill); COLOR(prefix ".disabledFill", member.disabledFill); \
        COLOR(prefix ".normalBorder", member.normalBorder); COLOR(prefix ".hoveredBorder", member.hoveredBorder); COLOR(prefix ".pressedBorder", member.pressedBorder); COLOR(prefix ".selectedBorder", member.selectedBorder); COLOR(prefix ".disabledBorder", member.disabledBorder); \
        COLOR(prefix ".normalText", member.normalText); COLOR(prefix ".hoveredText", member.hoveredText); COLOR(prefix ".pressedText", member.pressedText); COLOR(prefix ".selectedText", member.selectedText); COLOR(prefix ".disabledText", member.disabledText); \
        COLOR(prefix ".capturingFill", member.capturingFill); COLOR(prefix ".capturingBorder", member.capturingBorder); COLOR(prefix ".capturingText", member.capturingText)
        STATES("button", colors.button.colors); STATES("panel", colors.panel.colors); STATES("row", colors.row.colors);
        STATES("scrollbar.track", colors.scrollbar.trackColors); STATES("scrollbar.thumb", colors.scrollbar.thumbColors);
        STATES("tooltip", colors.tooltip.colors);
#undef STATES
        auto skin = [&](const std::string& prefix, UIChromeSkin ScreenTheme::* member)
        {
            auto boolean = [&](const char* name, bool UIChromeSkin::* field) { Add<bool>(out, prefix + name, "bool", 0, 1, [=](ScreenTheme& t) -> bool& { return (t.*member).*field; }); };
            auto text = [&](const char* name, std::string UIChromeSkin::* field) { Add<std::string>(out, prefix + name, "string", 0, 0, [=](ScreenTheme& t) -> std::string& { return (t.*member).*field; }); };
            auto number = [&](const char* name, float UIChromeSkin::* field) { Add<float>(out, prefix + name, "number", 0, 16, [=](ScreenTheme& t) -> float& { return (t.*member).*field; }); };
            boolean(".enabled", &UIChromeSkin::enabled); boolean(".nineSlice", &UIChromeSkin::isNinePatch);
            boolean(".tile", &UIChromeSkin::tile);   // nine-slice only: repeat the centre art instead of stretching it
            text(".atlas", &UIChromeSkin::atlasName); text(".region", &UIChromeSkin::regionName);
            text(".hoverRegion", &UIChromeSkin::hoverRegionName); text(".pressedRegion", &UIChromeSkin::pressedRegionName); text(".selectedRegion", &UIChromeSkin::selectedRegionName);
            number(".brightness", &UIChromeSkin::normalBrightness); number(".hoverBrightness", &UIChromeSkin::hoverBrightness); number(".pressedBrightness", &UIChromeSkin::pressedBrightness); number(".selectedBrightness", &UIChromeSkin::selectedBrightness);
            // Quarter turns of the sprite: 0 none, 1 clockwise 90, 2 clockwise 180, 3 clockwise 270.
            out.push_back({ prefix + ".rotation", "number", 0, 3,
                [=](const ScreenTheme& t) -> Json { return (int)(t.*member).rotation; },
                [=](ScreenTheme& t, const Json& v) { (t.*member).rotation = (UIDrawRotation)(v.get<int>() & 3); } });
            // 0 = nine-slice border cells at source size; above 0 they scale (see UIChromeSkin::cornerScale).
            Add<float>(out, prefix + ".cornerScale", "number", 0, 4, [=](ScreenTheme& t) -> float& { return (t.*member).cornerScale; });
            Add<int>(out, prefix + ".contentInset", "number", 0, 128,[=](ScreenTheme& t) -> int& { return (t.*member).contentInset; });
            const char* edge[4] = { ".border.left", ".border.top", ".border.right", ".border.bottom" };   // border[0..3] = L, T, R, B
            for (int i = 0; i < 4; ++i) Add<int>(out, prefix + edge[i], "number", 0, 256, [=](ScreenTheme& t) -> int& { return (t.*member).border[i]; });
            // Shorthand: reads the left border, writes all four. Not part of Dump or Diff.
            out.push_back({ prefix + ".border", "number", 0, 256,
                [=](const ScreenTheme& t) -> Json { return (t.*member).border[0]; },
                [=](ScreenTheme& t, const Json& v) { const int n = v.get<int>(); for (int& b : (t.*member).border) b = n; }, true });
        };
        skin("button.skin", &ScreenTheme::buttonSkin); skin("panel.skin", &ScreenTheme::panelSkin);
        skin("slider.trackSkin", &ScreenTheme::sliderTrackSkin); skin("slider.thumbSkin", &ScreenTheme::sliderThumbSkin);
        skin("checkbox.frameSkin", &ScreenTheme::checkboxFrameSkin); skin("checkbox.checkSkin", &ScreenTheme::checkboxCheckSkin);
        skin("radio.frameSkin", &ScreenTheme::radioFrameSkin); skin("radio.dotSkin", &ScreenTheme::radioDotSkin);
        skin("tabs.headSkin", &ScreenTheme::tabHeadSkin); skin("tabs.pageSkin", &ScreenTheme::tabPageSkin);
        skin("dropdown.skin", &ScreenTheme::optionButtonSkin); skin("scrollbar.trackSkin", &ScreenTheme::scrollbarTrackSkin); skin("scrollbar.thumbSkin", &ScreenTheme::scrollbarThumbSkin);
        skin("tooltip.skin", &ScreenTheme::tooltipSkin); skin("textField.skin", &ScreenTheme::textInputSkin);
        skin("window.skin", &ScreenTheme::windowSkin); skin("window.titleSkin", &ScreenTheme::windowTitleSkin); skin("popup.skin", &ScreenTheme::popupSkin);

        // "<widget>.radius" is a shorthand: one number for all four corners (it reads the
        // top-left one and is left out of Dump and Diff); the four corners have their own fields.
        auto radius = [&](const std::string& name, auto member)
        {
            out.push_back({ name, "number", 0, 1000,
                [member](const ScreenTheme& t) -> Json { return (t.colors.*member).cornerRadii.topLeft; },
                [member](ScreenTheme& t, const Json& v) { (t.colors.*member).cornerRadii = UICornerRadii(v.get<float>()); }, true });
            const char* corner[4] = { ".topLeft", ".topRight", ".bottomRight", ".bottomLeft" };
            float UICornerRadii::* const slot[4] = { &UICornerRadii::topLeft, &UICornerRadii::topRight, &UICornerRadii::bottomRight, &UICornerRadii::bottomLeft };
            for (int i = 0; i < 4; ++i)
                Add<float>(out, name + corner[i], "number", 0, 1000, [member, slot, i](ScreenTheme& t) -> float& { return (t.colors.*member).cornerRadii.*slot[i]; });
        };
        radius("button.radius", &UITheme::button); radius("panel.radius", &UITheme::panel);

        NUMBER("tooltip.maxWidth", colors.tooltip.maxWidth, 0, 2000); NUMBER("tooltip.border", colors.tooltip.borderThickness, 0, 64);
        COLOR("overlay.floatingFill", colors.overlay.floatingFill);
        NUMBER("animation.capturePulseSpeed", colors.animation.capturePulseSpeed, 0, 1000); NUMBER("animation.hoverFadeSpeed", colors.animation.hoverFadeSpeed, 0, 1000);
        NUMBER("animation.selectionFadeSpeed", colors.animation.selectionFadeSpeed, 0, 1000);
        NUMBER("layout.minPanelWidth", colors.layout.minPanelWidth, 0, 4000); NUMBER("layout.minPanelHeight", colors.layout.minPanelHeight, 0, 4000);
        NUMBER("layout.minButtonWidth", colors.layout.minButtonWidth, 0, 4000); NUMBER("layout.minButtonHeight", colors.layout.minButtonHeight, 0, 4000);
        NUMBER("scrollbar.minThumbHeight", colors.scrollbar.minThumbHeight, 0, 4000); NUMBER("scrollbar.maxThumbHeight", colors.scrollbar.maxThumbHeight, 0, 4000);
        NUMBER("scrollbar.fixedThumbWidth", colors.scrollbar.fixedThumbWidth, 0, 4000); NUMBER("scrollbar.fixedThumbHeight", colors.scrollbar.fixedThumbHeight, 0, 4000);
        NUMBER("scrollbar.fixedTrackHeight", colors.scrollbar.fixedTrackHeight, 0, 4000); NUMBER("scrollbar.thumbCenterInset", colors.scrollbar.thumbCenterInset, 0, 4000);
        NUMBER("scrollbar.border", colors.scrollbar.borderThickness, 0, 64); NUMBER("scrollbar.thumbInset", colors.scrollbar.thumbInset, 0, 200);
        Add<bool>(out, "scrollbar.showWhenNotNeeded", "bool", 0, 1, [](ScreenTheme& t) -> bool& { return t.colors.scrollbar.showWhenNotNeeded; });
        NUMBER("layout.itemGap", colors.layout.itemGap, 0, 200); NUMBER("layout.panelGap", colors.layout.panelGap, 0, 200);
        NUMBER("layout.contentGap", colors.layout.contentGap, 0, 200); NUMBER("layout.indent", colors.layout.indent, 0, 200);
        NUMBER("scrollbar.width", colors.scrollbar.width, 0, 100);
        COLOR("text.sectionHeader", colors.sectionHeaderText); COLOR("text.footer", colors.footerText); COLOR("text.status", colors.statusText);
        COLOR("textField.selectionFill", colors.textInput.selectionFill);
#undef NUMBER
#undef COLOR
        return out;
    }();
    return fields;
}

const UIThemeField* UIThemeField_Find(const std::string& name)
{
    static const auto index = []
    {
        std::unordered_map<std::string, size_t> map;
        const auto& fields = UIThemeFields();
        for (size_t i = 0; i < fields.size(); ++i) map.emplace(fields[i].name, i);
        return map;
    }();
    const auto found = index.find(name);
    return found == index.end() ? nullptr : &UIThemeFields()[found->second];
}

bool UIThemeFields_Apply(ScreenTheme& theme, const Json& values, std::vector<UIThemeFieldError>* errors)
{
    if (!values.is_object())
    {
        if (errors) errors->push_back({ "style", "Expected style object" });
        return false;
    }
    std::vector<UIThemeFieldError> local;
    ScreenTheme candidate = theme;
    for (auto item = values.begin(); item != values.end(); ++item)
    {
        const UIThemeField* field = UIThemeField_Find(item.key());
        if (!field || !ValueIsValid(*field, item.value()))
            local.push_back({ item.key(), kBadValue });
        else
            field->write(candidate, item.value());
    }
    if (errors) errors->insert(errors->end(), local.begin(), local.end());
    if (!local.empty()) return false;
    theme = std::move(candidate);
    return true;
}

Json UIThemeFields_Diff(const ScreenTheme& theme, const ScreenTheme& base)
{
    Json result = Json::object();
    for (const auto& field : UIThemeFields())
    {
        if (field.shorthand) continue;
        Json value = field.read(theme);
        if (value != field.read(base)) result[field.name] = std::move(value);
    }
    return result;
}

Json UIThemeFields_Dump(const ScreenTheme& theme)
{
    Json result = Json::object();
    for (const auto& field : UIThemeFields())
        if (!field.shorthand) result[field.name] = field.read(theme);
    return result;
}

float UIThemeFields_LinearToSrgb(float linear)
{
    const float e = Encode(linear);
    return e < 0.f ? 0.f : (e > 1.f ? 1.f : e);
}

// ---- Member-level comparison -------------------------------------------------------
//
// Compares the structs member by member, not through the field table, so that a member
// the table does not know is still seen. A new member of a struct must be added here
// and to the table (see ui_theme_fields.h).

namespace {

struct Comparer
{
    float tolerance;
    std::string first;   // path of the first difference; empty while equal

    bool Same(float a, float b) const { return a == b || std::fabs(a - b) <= tolerance; }
    void Float(const std::string& path, float a, float b) { if (first.empty() && !Same(a, b)) first = path; }
    void Int(const std::string& path, int a, int b) { if (first.empty() && a != b) first = path; }
    void Bool(const std::string& path, bool a, bool b) { if (first.empty() && a != b) first = path; }
    void Text(const std::string& path, const std::string& a, const std::string& b) { if (first.empty() && a != b) first = path; }

    void Colour(const std::string& path, const Vec4& a, const Vec4& b)
    {
        Float(path + ".x", a.x, b.x); Float(path + ".y", a.y, b.y); Float(path + ".z", a.z, b.z); Float(path + ".w", a.w, b.w);
    }
    void Edges(const std::string& path, const UIEdgeSizes& a, const UIEdgeSizes& b)
    {
        Float(path + ".left", a.left, b.left); Float(path + ".top", a.top, b.top);
        Float(path + ".right", a.right, b.right); Float(path + ".bottom", a.bottom, b.bottom);
    }
    void Corners(const std::string& path, const UICornerRadii& a, const UICornerRadii& b)
    {
        Float(path + ".topLeft", a.topLeft, b.topLeft); Float(path + ".topRight", a.topRight, b.topRight);
        Float(path + ".bottomRight", a.bottomRight, b.bottomRight); Float(path + ".bottomLeft", a.bottomLeft, b.bottomLeft);
    }
    void Set(const std::string& path, const UIColorSet& a, const UIColorSet& b)
    {
        Colour(path + ".normalFill", a.normalFill, b.normalFill); Colour(path + ".hoveredFill", a.hoveredFill, b.hoveredFill);
        Colour(path + ".pressedFill", a.pressedFill, b.pressedFill); Colour(path + ".selectedFill", a.selectedFill, b.selectedFill);
        Colour(path + ".disabledFill", a.disabledFill, b.disabledFill); Colour(path + ".capturingFill", a.capturingFill, b.capturingFill);
        Colour(path + ".normalBorder", a.normalBorder, b.normalBorder); Colour(path + ".hoveredBorder", a.hoveredBorder, b.hoveredBorder);
        Colour(path + ".pressedBorder", a.pressedBorder, b.pressedBorder); Colour(path + ".selectedBorder", a.selectedBorder, b.selectedBorder);
        Colour(path + ".disabledBorder", a.disabledBorder, b.disabledBorder); Colour(path + ".capturingBorder", a.capturingBorder, b.capturingBorder);
        Colour(path + ".normalText", a.normalText, b.normalText); Colour(path + ".hoveredText", a.hoveredText, b.hoveredText);
        Colour(path + ".pressedText", a.pressedText, b.pressedText); Colour(path + ".selectedText", a.selectedText, b.selectedText);
        Colour(path + ".disabledText", a.disabledText, b.disabledText); Colour(path + ".capturingText", a.capturingText, b.capturingText);
    }

    // Every member of UIChromeSkin.
    void Skin(const std::string& path, const UIChromeSkin& a, const UIChromeSkin& b)
    {
        Bool(path + ".enabled", a.enabled, b.enabled);
        Text(path + ".atlasName", a.atlasName, b.atlasName); Text(path + ".regionName", a.regionName, b.regionName);
        Text(path + ".hoverRegionName", a.hoverRegionName, b.hoverRegionName); Text(path + ".pressedRegionName", a.pressedRegionName, b.pressedRegionName);
        Text(path + ".selectedRegionName", a.selectedRegionName, b.selectedRegionName);
        Float(path + ".normalBrightness", a.normalBrightness, b.normalBrightness); Float(path + ".hoverBrightness", a.hoverBrightness, b.hoverBrightness);
        Float(path + ".pressedBrightness", a.pressedBrightness, b.pressedBrightness); Float(path + ".selectedBrightness", a.selectedBrightness, b.selectedBrightness);
        Bool(path + ".isNinePatch", a.isNinePatch, b.isNinePatch); Bool(path + ".tile", a.tile, b.tile);
        for (int i = 0; i < 4; ++i) Int(path + ".border[" + std::to_string(i) + "]", a.border[i], b.border[i]);
        Float(path + ".cornerScale", a.cornerScale, b.cornerScale);
        Int(path + ".contentInset", a.contentInset, b.contentInset);
        Int(path + ".rotation", (int)a.rotation, (int)b.rotation);
    }

    void Panel(const std::string& p, const UIPanelTheme& a, const UIPanelTheme& b)
    {
        Set(p + ".colors", a.colors, b.colors);
        Float(p + ".borderThickness", a.borderThickness, b.borderThickness);
        Float(p + ".titleBarBorderThickness", a.titleBarBorderThickness, b.titleBarBorderThickness);
        Float(p + ".separatorThickness", a.separatorThickness, b.separatorThickness);
        Edges(p + ".outerPadding", a.outerPadding, b.outerPadding); Edges(p + ".innerPadding", a.innerPadding, b.innerPadding);
        Corners(p + ".cornerRadii", a.cornerRadii, b.cornerRadii);
        Float(p + ".titleHeight", a.titleHeight, b.titleHeight); Float(p + ".footerHeight", a.footerHeight, b.footerHeight);
        Float(p + ".sectionHeaderExtraHeight", a.sectionHeaderExtraHeight, b.sectionHeaderExtraHeight);
    }
    void Row(const std::string& p, const UIRowTheme& a, const UIRowTheme& b)
    {
        Set(p + ".colors", a.colors, b.colors);
        Float(p + ".height", a.height, b.height); Float(p + ".gap", a.gap, b.gap);
        Float(p + ".labelFraction", a.labelFraction, b.labelFraction); Float(p + ".columnGap", a.columnGap, b.columnGap);
        Float(p + ".borderThickness", a.borderThickness, b.borderThickness); Float(p + ".highlightInset", a.highlightInset, b.highlightInset);
    }
    void Button(const std::string& p, const UIButtonTheme& a, const UIButtonTheme& b)
    {
        Set(p + ".colors", a.colors, b.colors);
        Float(p + ".width", a.width, b.width); Float(p + ".height", a.height, b.height); Float(p + ".gap", a.gap, b.gap);
        Float(p + ".borderThickness", a.borderThickness, b.borderThickness);
        Edges(p + ".padding", a.padding, b.padding); Corners(p + ".cornerRadii", a.cornerRadii, b.cornerRadii);
    }
    void Scrollbar(const std::string& p, const UIScrollbarTheme& a, const UIScrollbarTheme& b)
    {
        Set(p + ".trackColors", a.trackColors, b.trackColors); Set(p + ".thumbColors", a.thumbColors, b.thumbColors);
        Float(p + ".width", a.width, b.width); Float(p + ".minThumbHeight", a.minThumbHeight, b.minThumbHeight);
        Float(p + ".maxThumbHeight", a.maxThumbHeight, b.maxThumbHeight);
        Float(p + ".fixedThumbWidth", a.fixedThumbWidth, b.fixedThumbWidth); Float(p + ".fixedThumbHeight", a.fixedThumbHeight, b.fixedThumbHeight);
        Float(p + ".fixedTrackHeight", a.fixedTrackHeight, b.fixedTrackHeight); Float(p + ".thumbCenterInset", a.thumbCenterInset, b.thumbCenterInset);
        Float(p + ".borderThickness", a.borderThickness, b.borderThickness); Float(p + ".thumbInset", a.thumbInset, b.thumbInset);
        Bool(p + ".showWhenNotNeeded", a.showWhenNotNeeded, b.showWhenNotNeeded);
    }
    void Tooltip(const std::string& p, const UITooltipTheme& a, const UITooltipTheme& b)
    {
        Set(p + ".colors", a.colors, b.colors);
        Float(p + ".borderThickness", a.borderThickness, b.borderThickness);
        Edges(p + ".padding", a.padding, b.padding); Float(p + ".maxWidth", a.maxWidth, b.maxWidth);
    }
    void Overlay(const std::string& p, const UIOverlayTheme& a, const UIOverlayTheme& b)
    {
        Colour(p + ".modalDimColor", a.modalDimColor, b.modalDimColor); Colour(p + ".floatingFill", a.floatingFill, b.floatingFill);
    }
    void Animation(const std::string& p, const UIAnimationTheme& a, const UIAnimationTheme& b)
    {
        Float(p + ".capturePulseSpeed", a.capturePulseSpeed, b.capturePulseSpeed);
        Float(p + ".hoverFadeSpeed", a.hoverFadeSpeed, b.hoverFadeSpeed);
        Float(p + ".selectionFadeSpeed", a.selectionFadeSpeed, b.selectionFadeSpeed);
    }
    void Layout(const std::string& p, const UILayoutTheme& a, const UILayoutTheme& b)
    {
        Float(p + ".panelGap", a.panelGap, b.panelGap); Float(p + ".itemGap", a.itemGap, b.itemGap);
        Float(p + ".contentGap", a.contentGap, b.contentGap); Float(p + ".indent", a.indent, b.indent);
        Float(p + ".minPanelWidth", a.minPanelWidth, b.minPanelWidth); Float(p + ".minPanelHeight", a.minPanelHeight, b.minPanelHeight);
        Float(p + ".minButtonWidth", a.minButtonWidth, b.minButtonWidth); Float(p + ".minButtonHeight", a.minButtonHeight, b.minButtonHeight);
    }
    // Every member of UITheme.
    void Theme(const std::string& p, const UITheme& a, const UITheme& b)
    {
        Float(p + ".textScale", a.textScale, b.textScale);
        Colour(p + ".textInput.selectionFill", a.textInput.selectionFill, b.textInput.selectionFill);
        Panel(p + ".panel", a.panel, b.panel); Row(p + ".row", a.row, b.row); Button(p + ".button", a.button, b.button);
        Scrollbar(p + ".scrollbar", a.scrollbar, b.scrollbar); Tooltip(p + ".tooltip", a.tooltip, b.tooltip);
        Overlay(p + ".overlay", a.overlay, b.overlay); Animation(p + ".animation", a.animation, b.animation); Layout(p + ".layout", a.layout, b.layout);
        Colour(p + ".titleBarFill", a.titleBarFill, b.titleBarFill); Colour(p + ".titleText", a.titleText, b.titleText);
        Colour(p + ".bodyText", a.bodyText, b.bodyText); Colour(p + ".valueText", a.valueText, b.valueText);
        Colour(p + ".sectionHeaderText", a.sectionHeaderText, b.sectionHeaderText); Colour(p + ".footerText", a.footerText, b.footerText);
        Colour(p + ".statusText", a.statusText, b.statusText); Colour(p + ".disabledText", a.disabledText, b.disabledText);
        Colour(p + ".separatorColor", a.separatorColor, b.separatorColor);
    }
};

} // namespace

std::string ScreenTheme_FirstDifference(const ScreenTheme& a, const ScreenTheme& b, float tolerance)
{
    Comparer c{ tolerance, std::string() };
    c.Theme("colors", a.colors, b.colors);
    c.Skin("buttonSkin", a.buttonSkin, b.buttonSkin); c.Skin("panelSkin", a.panelSkin, b.panelSkin);
    c.Skin("sliderTrackSkin", a.sliderTrackSkin, b.sliderTrackSkin); c.Skin("sliderThumbSkin", a.sliderThumbSkin, b.sliderThumbSkin);
    c.Skin("checkboxFrameSkin", a.checkboxFrameSkin, b.checkboxFrameSkin); c.Skin("checkboxCheckSkin", a.checkboxCheckSkin, b.checkboxCheckSkin);
    c.Skin("radioFrameSkin", a.radioFrameSkin, b.radioFrameSkin); c.Skin("radioDotSkin", a.radioDotSkin, b.radioDotSkin);
    c.Skin("tabHeadSkin", a.tabHeadSkin, b.tabHeadSkin); c.Skin("tabPageSkin", a.tabPageSkin, b.tabPageSkin);
    c.Skin("tooltipSkin", a.tooltipSkin, b.tooltipSkin); c.Skin("textInputSkin", a.textInputSkin, b.textInputSkin);
    c.Skin("optionButtonSkin", a.optionButtonSkin, b.optionButtonSkin);
    c.Skin("scrollbarTrackSkin", a.scrollbarTrackSkin, b.scrollbarTrackSkin); c.Skin("scrollbarThumbSkin", a.scrollbarThumbSkin, b.scrollbarThumbSkin);
    c.Skin("windowSkin", a.windowSkin, b.windowSkin); c.Skin("windowTitleSkin", a.windowTitleSkin, b.windowTitleSkin); c.Skin("popupSkin", a.popupSkin, b.popupSkin);
    c.Float("sliderTrackHeight", a.sliderTrackHeight, b.sliderTrackHeight); c.Float("sliderThumbWidth", a.sliderThumbWidth, b.sliderThumbWidth);
    c.Float("sliderThumbHeight", a.sliderThumbHeight, b.sliderThumbHeight);
    c.Float("sliderThumbCenterInset", a.sliderThumbCenterInset, b.sliderThumbCenterInset);
    return c.first;
}
