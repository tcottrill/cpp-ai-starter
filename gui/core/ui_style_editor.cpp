// SPDX-License-Identifier: MIT
#include "ui_style_editor.h"
#include "ui_theme_fields.h"
#include "ui_context.h"
#include "atomic_file.h"
#include "json.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>

namespace
{
// One slider of the editor: a number field of the shared table, or one channel
// of a colour field. The table (ui_theme_fields.h) owns names, types and the
// reading and writing; this list only chooses which fields get a slider, what
// the slider is labelled and its curated range. Colour channels are shown and
// edited LINEAR (0..3 = r, g, b, a); the saved file holds the table's values.
struct Control
{
    std::string label;       // shown on the slider
    std::string field;       // name in the table
    int channel = -1;        // -1 = a number field
    float minimum = 0.f, maximum = 1.f;
    bool integer = false;
    std::string TableName() const
    {
        static const char* suffix[] = { ".r", ".g", ".b", ".a" };
        return channel < 0 ? field : field + suffix[channel];
    }
};
const std::vector<Control>& Controls()
{
    static const std::vector<Control> controls = []
    {
        std::vector<Control> result;
        auto number = [&](const char* label, const char* field, float min, float max)
        { result.push_back({ label, field, -1, min, max, false }); };
        auto color = [&](const char* label, const char* field)
        {
            const char* suffix[] = { ".r", ".g", ".b", ".a" };
            for (int channel = 0; channel < 4; ++channel)
                result.push_back({ std::string(label) + suffix[channel], field, channel, 0.f, 1.f, false });
        };
        number("textScale", "text.scale", .5f, 2.f);
        number("row.height", "row.height", 16.f, 80.f);
        number("row.gap", "row.gap", 0.f, 32.f);
        number("layout.itemGap", "layout.itemGap", 0.f, 40.f);
        number("panel.border", "panel.border", 0.f, 8.f);
        number("button.border", "button.border", 0.f, 8.f);
        number("button.radius", "button.radius", 0.f, 30.f);
        number("button.padding.left", "button.padding.left", 0.f, 48.f);
        number("button.padding.right", "button.padding.right", 0.f, 48.f);
        number("button.padding.top", "button.padding.top", 0.f, 32.f);
        number("button.padding.bottom", "button.padding.bottom", 0.f, 32.f);
        number("panel.padding.left", "panel.padding.left", 0.f, 48.f);
        number("panel.padding.right", "panel.padding.right", 0.f, 48.f);
        number("panel.padding.top", "panel.padding.top", 0.f, 48.f);
        number("panel.padding.bottom", "panel.padding.bottom", 0.f, 48.f);
        color("bodyText", "text.color");
        color("panel.fill", "panel.normalFill");
        color("button.fill", "button.normalFill");
        color("button.hover", "button.hoveredFill");
        color("button.text", "button.normalText");
        number("button.skin.brightness", "button.skin.brightness", 0.f, 2.f);
        number("panel.skin.brightness", "panel.skin.brightness", 0.f, 2.f);
        result.push_back({ "textField.skin.contentInset", "textField.skin.contentInset", -1, 0.f, 64.f, true });
        number("textField.skin.brightness", "textField.skin.brightness", 0.f, 2.f);
        return result;
    }();
    return controls;
}
const UIThemeField& TableField(const Control& control)
{
    return *UIThemeField_Find(control.field);
}
float Read(const ScreenTheme& theme, const Control& control)
{
    const nlohmann::json value = TableField(control).read(theme);
    if (control.channel < 0)
        return value.get<float>();
    if (control.channel == 3)
        return value[3].get<float>();
    return Srgb_ChannelToLinear(value[control.channel].get<float>());
}
void Write(ScreenTheme& theme, const Control& control, float value)
{
    value = std::clamp(value, control.minimum, control.maximum);
    const UIThemeField& field = TableField(control);
    if (control.channel < 0)
    {
        field.write(theme, control.integer ? nlohmann::json((int)std::round(value)) : nlohmann::json(value));
        return;
    }
    nlohmann::json color = field.read(theme);
    color[control.channel] = control.channel == 3 ? value : UIThemeFields_LinearToSrgb(value);
    field.write(theme, color);
}
const Control* FindControl(const std::string& name)
{
    for (const auto& control : Controls())
        if (control.label == name || control.TableName() == name)
            return &control;
    return nullptr;
}
nlohmann::json ReadDocument(const std::string& path)
{
    std::ifstream stream(path);
    if (!stream)
        return nlohmann::json::object();
    auto data = nlohmann::json::parse(stream, nullptr, false);
    return data.is_object() ? data : nlohmann::json::object();
}
}
UIStyleEditor& UIStyleEditor::Get()
{
    static UIStyleEditor editor;
    return editor;
}
void UIStyleEditor::Activate(const ScreenTheme& defaults, ScreenTheme& screen, UITheme& colors)
{
    // Capture freshly constructed code defaults before looking at disk.
    defaults_ = defaults;
    edited_ = defaults;
    const auto document = ReadDocument(path_);
    const auto theme = document.find(defaults.name);
    if (theme != document.end() && theme->is_object())
    {
        for (auto entry = theme->begin(); entry != theme->end(); ++entry)
        {
            // A number with a slider keeps the curated range; everything else
            // in the table is applied as the table validates it.
            const Control* control = nullptr;
            for (const auto& candidate : Controls())
                if (candidate.channel < 0 && candidate.field == entry.key())
                    control = &candidate;
            if (control)
            {
                if (!entry->is_number())
                    continue;
                const double value = entry->get<double>();
                if (!std::isfinite(value))
                    continue;
                if (control->integer && std::trunc(value) != value)
                    continue;
                Write(edited_, *control, (float)std::clamp(value, (double)control->minimum, (double)control->maximum));
            }
            else
            {
                nlohmann::json one = nlohmann::json::object();
                one[entry.key()] = entry.value();
                UIThemeFields_Apply(edited_, one);
            }
        }
    }
    pending_ = true;
    ApplyPending(screen, colors);
}
void UIStyleEditor::ApplyPending(ScreenTheme& screen, UITheme& colors)
{
    if (!pending_)
        return;
    screen = edited_;
    colors = edited_.colors;
    pending_ = false;
}
bool UIStyleEditor::SetField(const std::string& name, float value)
{
    if (!std::isfinite(value))
        return false;
    const Control* control = FindControl(name);
    if (!control)
        return false;
    Write(edited_, *control, value);
    pending_ = true;
    return true;
}
bool UIStyleEditor::Save()
{
    auto document = ReadDocument(path_);
    auto changed = UIThemeFields_Diff(edited_, defaults_);
    document[edited_.name] = std::move(changed);
    std::string error;
    return AtomicFile::Write(path_, document.dump(2) + "\n", error);
}
void UIStyleEditor::Revert()
{
    edited_ = defaults_;
    pending_ = true;
}
void UIStyleEditor::Emit(UIContext& context, unsigned windowFlags)
{
    if (!open)
        return;
    const unsigned flags = UIWindow_Movable | UIWindow_Resizable | UIWindow_Collapsible | windowFlags;
    // Right-hand side of the canvas (x = 1010 at 1920 wide), kept inside it.
    const Vec2 canvas = context.CanvasSize();
    const float width = std::min(690.f, canvas.x), height = std::min(690.f, canvas.y);
    const Rect2D initial(std::clamp(canvas.x - 910.f, 0.f, canvas.x - width),
                         std::clamp(290.f, 0.f, canvas.y - height), width, height);
    if (context.BeginWindow("Style editor##ui-style-editor", initial, flags))
    {
        context.Label(edited_.name.c_str());
        if (context.Button("Save overrides"))
            Save();
        context.SameLine();
        if (context.Button("Revert"))
            Revert();
        context.SameLine();
        if (context.Button("Close"))
            open = false;
        context.Label("Changes apply next frame. Colours are linear RGBA.");
        // One label column for every field so the sliders line up.
        float labelWidth = 0.f;
        for (const auto& control : Controls())
            labelWidth = (std::max)(labelWidth, context.CalcTextSize(control.label.c_str()).x);
        context.PushLabelWidth(labelWidth + 16.f);
        for (const auto& control : Controls())
        {
            // Sliders normalize their argument even without input. Normalize
            // the display copy so opening this window cannot edit a factory
            // default that intentionally lies outside the curated range.
            float value = std::clamp(Read(edited_, control), control.minimum, control.maximum);
            context.SetNextItemWidth(-1.f);
            if (context.SliderFloat(control.label.c_str(), value, control.minimum, control.maximum))
                SetField(control.label, value);
        }
        context.PopLabelWidth();
    }
    context.EndWindow();
}
