// SPDX-License-Identifier: MIT
#include "ui_theme_fields.h"
#include <cmath>
#include <unordered_map>

using Json = nlohmann::json;

namespace {

// Linear to sRGB for one colour channel, held to 0..1 so that a value read here
// always passes the 0..1 check of the array form.
float Encode(float v)
{
    const float e = v <= .0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.f / 2.4f) - .055f;
    return e < 0.f ? 0.f : (e > 1.f ? 1.f : e);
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
            return Json::array({ Encode(v.x), Encode(v.y), Encode(v.z), v.w });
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
        NUMBER("text.scale", colors.textScale, .25f, 4.f);
        COLOR("text.color", colors.bodyText); COLOR("text.value", colors.valueText); COLOR("text.title", colors.titleText);
        COLOR("text.disabled", colors.disabledText); COLOR("window.titleFill", colors.titleBarFill); COLOR("separator.color", colors.separatorColor);
        COLOR("modal.dim", colors.overlay.modalDimColor);
        NUMBER("panel.border", colors.panel.borderThickness, 0, 16); NUMBER("panel.titleHeight", colors.panel.titleHeight, 16, 100);
        NUMBER("button.border", colors.button.borderThickness, 0, 16);
        NUMBER("row.height", colors.row.height, 8, 200); NUMBER("row.gap", colors.row.gap, 0, 100);
        NUMBER("slider.trackHeight", sliderTrackHeight, 0, 100); NUMBER("slider.thumbWidth", sliderThumbWidth, 0, 100);
        NUMBER("slider.thumbHeight", sliderThumbHeight, 0, 100); NUMBER("slider.thumbInset", sliderThumbCenterInset, 0, 100);
#define EDGES(prefix, member) NUMBER(prefix ".left", member.left, 0, 200); NUMBER(prefix ".top", member.top, 0, 200); NUMBER(prefix ".right", member.right, 0, 200); NUMBER(prefix ".bottom", member.bottom, 0, 200)
        EDGES("button.padding", colors.button.padding); EDGES("panel.padding", colors.panel.innerPadding);
#undef EDGES
#define STATES(prefix, member) \
        COLOR(prefix ".normalFill", member.normalFill); COLOR(prefix ".hoveredFill", member.hoveredFill); COLOR(prefix ".pressedFill", member.pressedFill); COLOR(prefix ".selectedFill", member.selectedFill); COLOR(prefix ".disabledFill", member.disabledFill); \
        COLOR(prefix ".normalBorder", member.normalBorder); COLOR(prefix ".hoveredBorder", member.hoveredBorder); COLOR(prefix ".pressedBorder", member.pressedBorder); COLOR(prefix ".selectedBorder", member.selectedBorder); COLOR(prefix ".disabledBorder", member.disabledBorder); \
        COLOR(prefix ".normalText", member.normalText); COLOR(prefix ".hoveredText", member.hoveredText); COLOR(prefix ".pressedText", member.pressedText); COLOR(prefix ".selectedText", member.selectedText); COLOR(prefix ".disabledText", member.disabledText)
        STATES("button", colors.button.colors); STATES("panel", colors.panel.colors); STATES("row", colors.row.colors);
        STATES("scrollbar.track", colors.scrollbar.trackColors); STATES("scrollbar.thumb", colors.scrollbar.thumbColors);
#undef STATES
        auto skin = [&](const std::string& prefix, UIChromeSkin ScreenTheme::* member)
        {
            auto boolean = [&](const char* name, bool UIChromeSkin::* field) { Add<bool>(out, prefix + name, "bool", 0, 1, [=](ScreenTheme& t) -> bool& { return (t.*member).*field; }); };
            auto text = [&](const char* name, std::string UIChromeSkin::* field) { Add<std::string>(out, prefix + name, "string", 0, 0, [=](ScreenTheme& t) -> std::string& { return (t.*member).*field; }); };
            auto number = [&](const char* name, float UIChromeSkin::* field) { Add<float>(out, prefix + name, "number", 0, 4, [=](ScreenTheme& t) -> float& { return (t.*member).*field; }); };
            boolean(".enabled", &UIChromeSkin::enabled); boolean(".nineSlice", &UIChromeSkin::isNinePatch);
            text(".atlas", &UIChromeSkin::atlasName); text(".region", &UIChromeSkin::regionName);
            text(".hoverRegion", &UIChromeSkin::hoverRegionName); text(".pressedRegion", &UIChromeSkin::pressedRegionName); text(".selectedRegion", &UIChromeSkin::selectedRegionName);
            number(".brightness", &UIChromeSkin::normalBrightness); number(".hoverBrightness", &UIChromeSkin::hoverBrightness); number(".pressedBrightness", &UIChromeSkin::pressedBrightness); number(".selectedBrightness", &UIChromeSkin::selectedBrightness);
            Add<int>(out, prefix + ".contentInset", "number", 0, 128, [=](ScreenTheme& t) -> int& { return (t.*member).contentInset; });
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

        // One number for all four corners; reads the top-left one.
        auto radius = [&](const char* name, auto member)
        {
            out.push_back({ name, "number", 0, 100,
                [member](const ScreenTheme& t) -> Json { return (t.colors.*member).cornerRadii.topLeft; },
                [member](ScreenTheme& t, const Json& v) { (t.colors.*member).cornerRadii = UICornerRadii(v.get<float>()); } });
        };
        radius("button.radius", &UITheme::button); radius("panel.radius", &UITheme::panel);

        COLOR("tooltip.normalFill", colors.tooltip.colors.normalFill); COLOR("tooltip.normalBorder", colors.tooltip.colors.normalBorder);
        COLOR("tooltip.normalText", colors.tooltip.colors.normalText);
        NUMBER("tooltip.maxWidth", colors.tooltip.maxWidth, 0, 2000);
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

float UIThemeFields_LinearToSrgb(float linear) { return Encode(linear); }
