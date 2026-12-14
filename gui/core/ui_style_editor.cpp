// SPDX-License-Identifier: MIT
#include "ui_style_editor.h"
#include "ui_context.h"
#include "atomic_file.h"
#include "json.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>

namespace
{
struct Field
{
    std::string name;
    std::function<float*(ScreenTheme&)> number;
    std::function<int*(ScreenTheme&)> integer;
    float minimum = 0.f, maximum = 1.f;
    float Read(ScreenTheme& theme) const
    {
        return number ? *number(theme) : (float)*integer(theme);
    }
    void Write(ScreenTheme& theme, float value) const
    {
        value = std::clamp(value, minimum, maximum);
        if (number)
            *number(theme) = value;
        else
            *integer(theme) = (int)std::round(value);
    }
};
const std::vector<Field>& Fields()
{
    static const std::vector<Field> fields = []
    {
        std::vector<Field> result;
        auto number = [&](const char* name, std::function<float*(ScreenTheme&)> pointer, float min, float max)
        { result.push_back({ name, pointer, {}, min, max }); };
        auto color = [&](const char* name, std::function<Vec4*(ScreenTheme&)> pointer)
        {
            const char* suffix[] = { ".r", ".g", ".b", ".a" };
            for (int channel = 0; channel < 4; ++channel)
                result.push_back({ std::string(name) + suffix[channel],
                    [pointer, channel](ScreenTheme& t)
                    {
                        Vec4& value = *pointer(t);
                        switch (channel)
                        {
                        case 0: return &value.x;
                        case 1: return &value.y;
                        case 2: return &value.z;
                        default: return &value.w;
                        }
                    }, {}, 0.f, 1.f });
        };
        number("textScale", [](ScreenTheme& t) { return &t.colors.textScale; }, .5f, 2.f);
        number("row.height", [](ScreenTheme& t) { return &t.colors.row.height; }, 16.f, 80.f);
        number("row.gap", [](ScreenTheme& t) { return &t.colors.row.gap; }, 0.f, 32.f);
        number("layout.itemGap", [](ScreenTheme& t) { return &t.colors.layout.itemGap; }, 0.f, 40.f);
        number("panel.border", [](ScreenTheme& t) { return &t.colors.panel.borderThickness; }, 0.f, 8.f);
        number("button.border", [](ScreenTheme& t) { return &t.colors.button.borderThickness; }, 0.f, 8.f);
        number("button.radius", [](ScreenTheme& t) { return &t.colors.button.cornerRadii.topLeft; }, 0.f, 30.f);
        number("button.padding.left", [](ScreenTheme& t) { return &t.colors.button.padding.left; }, 0.f, 48.f);
        number("button.padding.right", [](ScreenTheme& t) { return &t.colors.button.padding.right; }, 0.f, 48.f);
        number("button.padding.top", [](ScreenTheme& t) { return &t.colors.button.padding.top; }, 0.f, 32.f);
        number("button.padding.bottom", [](ScreenTheme& t) { return &t.colors.button.padding.bottom; }, 0.f, 32.f);
        number("panel.padding.left", [](ScreenTheme& t) { return &t.colors.panel.innerPadding.left; }, 0.f, 48.f);
        number("panel.padding.right", [](ScreenTheme& t) { return &t.colors.panel.innerPadding.right; }, 0.f, 48.f);
        number("panel.padding.top", [](ScreenTheme& t) { return &t.colors.panel.innerPadding.top; }, 0.f, 48.f);
        number("panel.padding.bottom", [](ScreenTheme& t) { return &t.colors.panel.innerPadding.bottom; }, 0.f, 48.f);
        color("bodyText", [](ScreenTheme& t) { return &t.colors.bodyText; });
        color("panel.fill", [](ScreenTheme& t) { return &t.colors.panel.colors.normalFill; });
        color("button.fill", [](ScreenTheme& t) { return &t.colors.button.colors.normalFill; });
        color("button.hover", [](ScreenTheme& t) { return &t.colors.button.colors.hoveredFill; });
        color("button.text", [](ScreenTheme& t) { return &t.colors.button.colors.normalText; });
        number("button.skin.brightness", [](ScreenTheme& t) { return &t.buttonSkin.normalBrightness; }, 0.f, 2.f);
        number("panel.skin.brightness", [](ScreenTheme& t) { return &t.panelSkin.normalBrightness; }, 0.f, 2.f);
        result.push_back({ "textField.skin.contentInset", {}, [](ScreenTheme& t) { return &t.textInputSkin.contentInset; }, 0.f, 64.f });
        number("textField.skin.brightness", [](ScreenTheme& t) { return &t.textInputSkin.normalBrightness; }, 0.f, 2.f);
        return result;
    }();
    return fields;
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
        for (const auto& field : Fields())
        {
            const auto entry = theme->find(field.name);
            if (entry == theme->end() || !entry->is_number())
                continue;
            const double value = entry->get<double>();
            if (!std::isfinite(value))
                continue;
            if (field.integer && std::trunc(value) != value)
                continue;
            field.Write(edited_, (float)std::clamp(value, (double)field.minimum, (double)field.maximum));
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
    for (const auto& field : Fields())
    {
        if (field.name != name)
            continue;
        field.Write(edited_, value);
        pending_ = true;
        return true;
    }
    return false;
}
bool UIStyleEditor::Save()
{
    auto document = ReadDocument(path_);
    auto changed = nlohmann::json::object();
    for (const auto& field : Fields())
    {
        const float value = field.Read(edited_);
        if (value == field.Read(defaults_))
            continue;
        if (field.integer)
            changed[field.name] = (int)value;
        else
            changed[field.name] = value;
    }
    document[edited_.name] = std::move(changed);
    std::string error;
    return AtomicFile::Write(path_, document.dump(2) + "\n", error);
}
void UIStyleEditor::Revert()
{
    for (const auto& field : Fields())
    {
        if (field.number)
            *field.number(edited_) = *field.number(defaults_);
        else
            *field.integer(edited_) = *field.integer(defaults_);
    }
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
        for (const auto& field : Fields())
            labelWidth = (std::max)(labelWidth, context.CalcTextSize(field.name.c_str()).x);
        context.PushLabelWidth(labelWidth + 16.f);
        for (const auto& field : Fields())
        {
            // Sliders normalize their argument even without input. Normalize
            // the display copy so opening this window cannot edit a factory
            // default that intentionally lies outside the curated range.
            float value = std::clamp(field.Read(edited_), field.minimum, field.maximum);
            context.SetNextItemWidth(-1.f);
            if (context.SliderFloat(field.name.c_str(), value, field.minimum, field.maximum))
                SetField(field.name, value);
        }
        context.PopLabelWidth();
    }
    context.EndWindow();
}
