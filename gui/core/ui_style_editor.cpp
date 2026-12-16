// SPDX-License-Identifier: MIT
#include "ui_style_editor.h"
#include "ui_theme_fields.h"
#include "ui_context.h"
#include "ui_skin_file.h"
#include "ui_atlas_cache.h"
#include "ui_widgets.h"
#include "atomic_file.h"
#include "json.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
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
// The skin slots the border editor offers: the field-table prefix and the theme member.
struct SkinSlot { const char* name; UIChromeSkin ScreenTheme::* member; };
const SkinSlot kSkinSlots[] = {
    { "button.skin", &ScreenTheme::buttonSkin }, { "panel.skin", &ScreenTheme::panelSkin },
    { "slider.trackSkin", &ScreenTheme::sliderTrackSkin }, { "slider.thumbSkin", &ScreenTheme::sliderThumbSkin },
    { "checkbox.frameSkin", &ScreenTheme::checkboxFrameSkin }, { "checkbox.checkSkin", &ScreenTheme::checkboxCheckSkin },
    { "radio.frameSkin", &ScreenTheme::radioFrameSkin }, { "radio.dotSkin", &ScreenTheme::radioDotSkin },
    { "tabs.headSkin", &ScreenTheme::tabHeadSkin }, { "tabs.pageSkin", &ScreenTheme::tabPageSkin },
    { "dropdown.skin", &ScreenTheme::optionButtonSkin }, { "scrollbar.trackSkin", &ScreenTheme::scrollbarTrackSkin },
    { "scrollbar.thumbSkin", &ScreenTheme::scrollbarThumbSkin }, { "tooltip.skin", &ScreenTheme::tooltipSkin },
    { "textField.skin", &ScreenTheme::textInputSkin }, { "window.skin", &ScreenTheme::windowSkin },
    { "window.titleSkin", &ScreenTheme::windowTitleSkin }, { "popup.skin", &ScreenTheme::popupSkin },
};
const int kSkinSlotCount = (int)(sizeof(kSkinSlots) / sizeof(kSkinSlots[0]));
constexpr int kMaxBorder = 256;           // the field table's range for a border edge
constexpr float kImageBudgetW = 256.f;    // the enlarged region fits this box (integer zoom)
constexpr float kImageBudgetH = 192.f;
constexpr float kLabelWidth = 112.f;      // the label column of the border editor
constexpr float kFieldWidth = kLabelWidth + 110.f;   // label column plus the field
constexpr float kGrabDistance = 8.f;      // pixels from a guide at which a press picks it up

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
    // An offer to overwrite belongs to the skin that was being edited when the file was refused.
    overwritePath_.clear();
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
        if (skinTools)
        {
            context.InputText("skin name##ui-style-skin-name", skinName_);
            context.SameLine();
            if (context.Button("Save as skin"))
                SaveFromEditor(false);
            context.SameLine();
            if (context.Button("Skin art"))
                skinArtOpen = !skinArtOpen;
            // After a refusal because the file exists: a second, deliberate press replaces it.
            // The offer is for that one file: a name or skin that points somewhere else withdraws it
            // for good (it does not come back when the name is typed back).
            if (!overwritePath_.empty() && CurrentSkinTarget().path != overwritePath_)
                overwritePath_.clear();
            if (!overwritePath_.empty())
            {
                context.SameLine();
                if (context.Button("Overwrite"))
                    SaveFromEditor(true);
            }
            if (!skinStatus_.empty())
                context.Label(skinStatus_.c_str());
        }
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
    if (skinArtOpen)
        DrawSkinArtPanel(context, edited_);
}

// ---- Skins -----------------------------------------------------------------

UIStyleEditor::SkinTarget UIStyleEditor::CurrentSkinTarget() const
{
    SkinTarget target;
    target.name = skinName_.empty() ? edited_.name + "-edit" : skinName_;
    target.nameOk = !target.name.empty();
    for (char ch : target.name)
        target.nameOk = target.nameOk && (std::isalnum((unsigned char)ch) || ch == '_' || ch == '-');
    UISkinInfo source;
    const bool fromSkin = UISkin_Info(defaults_.name, source);
    // Under its own name a loaded skin is saved back to its own file.
    target.path = skinFolder_ + (skinFolder_.empty() || skinFolder_.back() == '/' ? "" : "/") + target.name + ".skin.json";
    if (fromSkin && target.name == defaults_.name)
        target.path = source.file;
    else if (fromSkin && !source.file.empty() && target.nameOk)
    {
        // A name that differs from the loaded one only by letter case names the same file on a
        // case-insensitive volume: save into the skin's own file under the skin's own name.
        auto lower = [](std::string text) { for (char& ch : text) ch = (char)std::tolower((unsigned char)ch); return text; };
        std::error_code exists, same;
        if (lower(target.name) == lower(defaults_.name) && std::filesystem::exists(std::filesystem::path(target.path), exists) && !exists &&
            std::filesystem::equivalent(std::filesystem::path(target.path), std::filesystem::path(source.file), same) && !same)
        {
            target.path = source.file;
            target.name = defaults_.name;
        }
    }
    target.base = fromSkin ? source.base : defaults_.name;
    return target;
}

void UIStyleEditor::SaveFromEditor(bool overwrite)
{
    const SkinTarget target = CurrentSkinTarget();
    // An Overwrite press only counts for the file the refusal named.
    if (overwrite && target.path != overwritePath_)
        overwrite = false;
    overwritePath_.clear();
    std::string error;
    if (!target.nameOk)
        skinStatus_ = "A skin name uses letters, digits, '_' and '-'.";
    else if (SaveAsSkin(target.path, target.name, target.base, &error, overwrite))
    {
        UISkin_LoadFile(target.path);
        skinStatus_ = "Saved " + target.path;
    }
    else
    {
        skinStatus_ = error;
        if (!overwrite && WouldOverwrite(target.path))
        {
            overwritePath_ = target.path;
            skinStatus_ += " Press Overwrite to replace it.";
        }
    }
}

bool UIStyleEditor::WouldOverwrite(const std::string& path) const
{
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists(fs::path(path), ec) || ec)
        return false;
    UISkinInfo source;
    if (UISkin_Info(defaults_.name, source) && !source.file.empty())
    {
        std::error_code same;
        if (fs::equivalent(fs::path(path), fs::path(source.file), same) && !same)
            return false;
    }
    return true;
}

bool UIStyleEditor::SaveAsSkin(const std::string& path, const std::string& name, const std::string& baseName,
                               std::string* error, bool overwrite)
{
    namespace fs = std::filesystem;
    if (!overwrite && WouldOverwrite(path))
    {
        if (error)
            *error = "The file " + path + " already exists and is not the file this skin was loaded from; "
                     "nothing was written.";
        return false;
    }
    UISkinInfo source;
    const bool fromSkin = UISkin_Info(defaults_.name, source);
    // A loaded skin saved back into its own file (by file identity, so a different spelling or letter
    // case of the path still counts) keeps its name: renaming a skin in place is not supported (the next
    // reload would fail with "a reloaded file cannot change the skin's name"). A name that differs from
    // the loaded one only by letter case is saved under the loaded name; any other name is refused.
    std::string saveName = name, writePath = path;
    std::error_code exists, same;
    if (fromSkin && !source.file.empty() && fs::exists(fs::path(path), exists) && !exists &&
        fs::equivalent(fs::path(path), fs::path(source.file), same) && !same)
    {
        // The skin registry knows the file by one spelling of its path; write through that one.
        writePath = source.file;
        if (name != defaults_.name)
        {
            auto lower = [](std::string text) { for (char& ch : text) ch = (char)std::tolower((unsigned char)ch); return text; };
            if (lower(name) != lower(defaults_.name))
            {
                if (error)
                    *error = "The file " + path + " is the file the skin \"" + defaults_.name + "\" was loaded from; a loaded skin "
                             "cannot be renamed in place (the name \"" + name + "\" differs from it by more than letter case). "
                             "Save it to a new file instead.";
                return false;
            }
            saveName = defaults_.name;
        }
    }
    ScreenTheme theme = edited_;
    theme.name = saveName;
    // The atlases of the skin being edited, relative to the folder of the new file.
    std::vector<UISkinAtlasRef> atlases;
    if (fromSkin)
    {
        std::error_code ec;
        const fs::path folder = fs::absolute(fs::u8path(path), ec).parent_path().lexically_normal();
        for (const auto& atlas : source.atlases)
        {
            UISkinAtlasRef ref = atlas;
            const fs::path image = fs::u8path(atlas.image).lexically_normal(), regions = fs::u8path(atlas.regions).lexically_normal();
            const fs::path relImage = image.lexically_relative(folder), relRegions = regions.lexically_relative(folder);
            // No relative form (another drive): the absolute path stays and UISkin_SaveFile refuses it, saying why.
            ref.image = (relImage.empty() ? image : relImage).generic_u8string();
            ref.regions = (relRegions.empty() ? regions : relRegions).generic_u8string();
            atlases.push_back(ref);
        }
    }
    return UISkin_SaveFile(writePath, theme, baseName, atlases, error);
}

std::vector<std::string> UIStyleEditor::SkinSlotNames()
{
    std::vector<std::string> names;
    for (const auto& slot : kSkinSlots)
        names.push_back(slot.name);
    return names;
}

bool UIStyleEditor::SetSkinSlot(const std::string& slot)
{
    for (int i = 0; i < kSkinSlotCount; ++i)
        if (slot == kSkinSlots[i].name)
        {
            skinSlot_ = i;
            dragEdge_ = -1;
            return true;
        }
    return false;
}

void UIStyleEditor::DrawSkinArtPanel(UIContext& context, ScreenTheme& theme)
{
    if (!skinArtOpen)
        return;
    view_ = SkinArtView();
    const Vec2 canvas = context.CanvasSize();
    const float width = std::min(680.f, canvas.x), height = std::min(600.f, canvas.y);
    const Rect2D initial(std::clamp(60.f, 0.f, canvas.x - width), std::clamp(60.f, 0.f, canvas.y - height), width, height);
    const unsigned flags = UIWindow_Movable | UIWindow_Resizable | UIWindow_Collapsible | UIWindow_NoSavedLayout;
    if (context.BeginWindow("Skin art##ui-skin-art", initial, flags))
    {
        const std::vector<std::string> slots = SkinSlotNames();
        context.Combo("slot##ui-skin-art-slot", skinSlot_, slots);
        context.SameLine();
        if (context.Button("Close##ui-skin-art-close"))
            skinArtOpen = false;
        skinSlot_ = std::clamp(skinSlot_, 0, kSkinSlotCount - 1);
        UIChromeSkin& skin = theme.*(kSkinSlots[skinSlot_].member);
        const std::string slotName = kSkinSlots[skinSlot_].name;

        UIAtlasRegion region;
        const std::vector<std::string> regionNames = UIAtlas_RegionNames(skin.atlasName);
        const bool atlasKnown = !skin.atlasName.empty() && UIAtlas_IsRegistered(skin.atlasName);
        const bool regionKnown = atlasKnown && UIAtlas_FindRegion(skin.atlasName, skin.regionName, region);
        if (!atlasKnown)
            view_.message = "This slot has no art: " + (skin.atlasName.empty() ? std::string("no atlas is set for ") + slotName
                                                                                 : "the atlas '" + skin.atlasName + "' is not registered") + ".";
        else
        {
            context.Label(("atlas: " + skin.atlasName).c_str());
            int index = -1;
            for (size_t i = 0; i < regionNames.size(); ++i)
                if (regionNames[i] == skin.regionName)
                    index = (int)i;
            if (context.Combo("region##ui-skin-art-region", index, regionNames) && index >= 0 && index < (int)regionNames.size())
            {
                skin.regionName = regionNames[index];
                pending_ = true;
                region = UIAtlasRegion();
                UIAtlas_FindRegion(skin.atlasName, skin.regionName, region);
                dragEdge_ = -1;
                view_.message.clear();
            }
            if (!UIAtlas_FindRegion(skin.atlasName, skin.regionName, region))
                view_.message = "The region '" + skin.regionName + "' is not in the atlas '" + skin.atlasName + "'. Pick one above.";
        }
        if (!view_.message.empty())
            context.Label(view_.message.c_str());
        else if (region.pxWidth > 0 && region.pxHeight > 0 && region.texture != 0)
        {
            const int regionW = region.pxWidth, regionH = region.pxHeight;
            const int zoom = std::clamp((int)std::floor(std::min(kImageBudgetW / (float)regionW, kImageBudgetH / (float)regionH)), 1, 8);
            // The borders as drawn: the theme's, else the ones the atlas authored.
            const bool themeBorder = skin.border[0] != 0 || skin.border[1] != 0 || skin.border[2] != 0 || skin.border[3] != 0;
            int border[4];
            for (int i = 0; i < 4; ++i)
                border[i] = themeBorder ? skin.border[i] : region.border[i];
            auto setBorder = [&](int edge, int value)
            {
                const int limit = std::min(edge == 1 || edge == 3 ? regionH : regionW, kMaxBorder);
                value = std::clamp(value, 0, limit);
                if (skin.border[0] == 0 && skin.border[1] == 0 && skin.border[2] == 0 && skin.border[3] == 0)
                    for (int i = 0; i < 4; ++i)
                        skin.border[i] = region.border[i];
                if (skin.border[edge] != value)
                {
                    skin.border[edge] = value;
                    pending_ = true;
                }
            };

            context.BeginColumns(2);
            const UIContext::PointerArea area = context.PointerSurface("image##ui-skin-art-image",
                Vec2((float)(regionW * zoom), (float)(regionH * zoom)));
            const Rect2D image = area.rect;
            context.DrawList().AddSpriteRect(image, region.texture, region.uv, Vec4(1.f, 1.f, 1.f, 1.f), 1.f, UIDrawLayer::ContentFront, 0);
            view_.hasImage = true;
            view_.image = image;
            view_.zoom = zoom;
            view_.regionWidth = regionW;
            view_.regionHeight = regionH;

            // Guide positions on screen: x for L and R, y for T and B.
            auto guide = [&](int edge) -> float
            {
                switch (edge)
                {
                case 0: return image.x + (float)(border[0] * zoom);
                case 1: return image.y + (float)(border[1] * zoom);
                case 2: return image.x + (float)((regionW - border[2]) * zoom);
                default: return image.y + (float)((regionH - border[3]) * zoom);
                }
            };
            if (area.pressed)
            {
                float best = kGrabDistance + 1.f;
                dragEdge_ = -1;
                for (int edge = 0; edge < 4; ++edge)
                {
                    const float pointer = edge == 0 || edge == 2 ? area.mouse.x : area.mouse.y;
                    const float distance = std::fabs(pointer - guide(edge));
                    if (distance < best)
                    {
                        best = distance;
                        dragEdge_ = edge;
                        dragOffset_ = pointer - guide(edge);
                    }
                }
            }
            if (!area.held)
                dragEdge_ = -1;
            if (dragEdge_ >= 0)
            {
                const bool horizontal = dragEdge_ == 0 || dragEdge_ == 2;
                const float local = (horizontal ? area.mouse.x - image.x : area.mouse.y - image.y) - dragOffset_;
                const int source = (int)std::lround(local / (float)zoom);
                const int full = horizontal ? regionW : regionH;
                setBorder(dragEdge_, dragEdge_ < 2 ? source : full - source);
                for (int i = 0; i < 4; ++i)
                    border[i] = skin.border[i];
            }
            const Vec4 normal(1.f, 0.25f, 0.25f, 1.f), grabbed(1.f, 0.9f, 0.2f, 1.f);
            for (int edge = 0; edge < 4; ++edge)
            {
                const Vec4 color = edge == dragEdge_ ? grabbed : normal;
                const float at = guide(edge);
                if (edge == 0 || edge == 2)
                    context.DrawList().AddRect(Rect2D(at - 1.f, image.y, 2.f, image.height), color, UIDrawLayer::ContentFront, 2);
                else
                    context.DrawList().AddRect(Rect2D(image.x, at - 1.f, image.width, 2.f), color, UIDrawLayer::ContentFront, 2);
            }

            // Under the image: what it is, where the borders come from and whether they act.
            context.Label(("region " + std::to_string(regionW) + " x " + std::to_string(regionH) + ", zoom " + std::to_string(zoom)).c_str());
            context.Label(themeBorder ? "borders: this skin" : "borders: from the atlas");
            if (!skin.isNinePatch)
            {
                // The borders only act when the slot is nine-sliced; the preview below shows the slice anyway.
                context.Label("nineSlice is off: borders do nothing.");
                view_.nineSliceOff = true;
            }

            context.NextColumn();
            // One label column for the five number fields, so the fields start at one x and have one width.
            context.PushLabelWidth(kLabelWidth);
            static const char* edgeLabel[4] = { "left##ui-skin-art-l", "top##ui-skin-art-t", "right##ui-skin-art-r", "bottom##ui-skin-art-b" };
            for (int edge = 0; edge < 4; ++edge)
            {
                int value = border[edge];
                context.SetNextItemWidth(kFieldWidth);
                if (context.DragInt(edgeLabel[edge], value, 1.f) && value != border[edge])
                {
                    setBorder(edge, value);
                    border[edge] = skin.border[edge];
                }
                view_.borderField[edge] = context.LastItemId();
            }
            float scale = skin.cornerScale;
            context.SetNextItemWidth(kFieldWidth);
            if (context.DragFloat("cornerScale##ui-skin-art-scale", scale, 0.05f))
            {
                scale = std::clamp(scale, 0.f, 4.f);
                if (scale != skin.cornerScale)
                {
                    skin.cornerScale = scale;
                    pending_ = true;
                }
            }
            view_.cornerScaleField = context.LastItemId();
            context.PopLabelWidth();
            context.EndColumns();

            // The slot's art nine-sliced at three sizes with the borders being edited, each with its caption.
            context.Label("Preview (nine-slice at three sizes)");
            UIChromeSkin preview = skin;
            preview.enabled = true;
            preview.isNinePatch = true;
            const Vec2 sizes[3] = { Vec2(72.f, 28.f), Vec2(180.f, 56.f), Vec2(320.f, 30.f) };
            const char* names[3] = { "small", "medium", "wide" };
            const float columnWidths[3] = { 88.f, 196.f, 336.f };
            context.BeginColumns(3, columnWidths);
            for (int i = 0; i < 3; ++i)
            {
                context.Image(0, sizes[i]);
                UIChrome_TryDrawSkinned(context.DrawList(), context.LastItemRect(), preview, UIVisualState::Normal, UIDrawLayer::ContentFront, 1);
                context.Label((std::string(names[i]) + " " + std::to_string((int)sizes[i].x) + " x " + std::to_string((int)sizes[i].y)).c_str());
                if (i < 2)
                    context.NextColumn();
            }
            context.EndColumns();
        }
        else
        {
            // The region is in the atlas but has no size or no texture: say so rather than show a blank panel.
            view_.message = "The region '" + skin.regionName + "' of the atlas '" + skin.atlasName +
                            "' cannot be shown: it has no size or no texture.";
            context.Label(view_.message.c_str());
        }
    }
    context.EndWindow();
}
