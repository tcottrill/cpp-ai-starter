// SPDX-License-Identifier: MIT
#include "ui_context_internal.h"
#include "ui_widgets.h"
#include "ui_text_input.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <type_traits>

namespace
{
    float Height(const UIContextImpl& c)
    {
        return (std::max)(c.theme->button.height,
            c.Measure("Ag").y + c.theme->button.padding.top + c.theme->button.padding.bottom);
    }

    UIVisualState Visual(const UIContextImpl& c, bool selected = false)
    {
        return UIElement_ResolveVisualState(!c.Disabled(), c.active == c.lastId,
            selected || c.focus == c.lastId, c.hot == c.lastId);
    }

    bool HasNav(const UIContextImpl& c, UINavigationKey key)
    {
        return std::find(c.nav.begin(), c.nav.end(), key) != c.nav.end();
    }

    FontHandle Font(const UIContextImpl& c) { return c.fonts ? c.fonts->ui : nullptr; }

    UITextInputStyle EditStyle(const UIContextImpl& c)
    {
        UITextInputStyle style;
        style.labelScale = c.theme->textScale;
        style.multiline = false;
        style.showPrompt = false;
        style.scrollbarWidth = 0.f;
        style.padding = (std::min)(c.theme->button.padding.top, c.theme->button.padding.left);
        return style;
    }

    // Keep the label outside the editable rectangle so it cannot be overwritten.
    Rect2D Field(UIContextImpl& c, const Rect2D& row, const std::string& label)
    {
        if (label.empty()) return row;
        // A pushed label width lines a form's fields up; otherwise measure.
        const float fixed = c.labelWidths.empty() ? 0.f : c.labelWidths.back();
        const float labelWidth = fixed > 0.f
            ? (std::min)(fixed, row.width)
            : (std::min)(c.Measure(label).x + c.theme->layout.itemGap, row.width * .5f);
        c.Text(Rect2D(row.x, row.y, labelWidth, row.height), label);
        return Rect2D(row.x + labelWidth, row.y, (std::max)(0.f, row.width - labelWidth), row.height);
    }

    void Edit(UIContextImpl& c, UIId id, UITextInputState& state, const Rect2D& rect,
        const UITextInputStyle& style)
    {
        auto input = c.WidgetInput();
        state.focused = c.focus == id && c.Allowed();
        UITextInputHandleInput(state, input, rect, Font(c), c.dt, false, style, *c.theme, false);
        if (c.Allowed() && c.focus == id && !state.focused) c.focus = 0;
        UITextInputAutoScrollToCaret(state, Font(c), rect, style);
        if (!c.Disabled())
        {
            UIEmitTextInput(c.draw, state, Font(c), rect, *c.theme, input, style);
            return;
        }
        UITheme grey = *c.theme;
        grey.button.colors.normalFill = grey.button.colors.disabledFill;
        grey.button.colors.normalBorder = grey.button.colors.disabledBorder;
        grey.button.colors.normalText = grey.button.colors.disabledText;
        grey.bodyText = grey.disabledText;
        UIEmitTextInput(c.draw, state, Font(c), rect, grey, input, style);
    }

    bool AcceptInteger(uint32_t c) { return (c >= '0' && c <= '9') || c == '-'; }
    bool AcceptDecimal(uint32_t c) { return AcceptInteger(c) || c == '.'; }

    UITextInputStyle WithFlags(UITextInputStyle style, unsigned flags)
    {
        style.readOnly = (flags & UIField_ReadOnly) != 0;
        style.secret = (flags & UIField_Password) != 0;
        if (flags & UIField_Integer) style.accept = AcceptInteger;
        if (flags & UIField_Decimal) style.accept = AcceptDecimal;
        return style;
    }

    // A password field: the mouse and the picture work on a line of dots, one for each
    // character, the keyboard on the real text.
    void EditSecret(UIContextImpl& c, UIId id, UITextInputState& state, const Rect2D& rect, const UITextInputStyle& style)
    {
        const auto toDot = [&](int at)
        {
            int dots = 0;
            for (int i = 0; i < at && i < static_cast<int>(state.text.size()); i = UITextInput_Utf8NextStart(state.text, i)) ++dots;
            return dots;
        };
        const auto fromDot = [&](int dots)
        {
            int at = 0;
            while (dots-- > 0 && at < static_cast<int>(state.text.size())) at = UITextInput_Utf8NextStart(state.text, at);
            return at;
        };
        const auto dotted = [&]
        {
            UITextInputState shown = state;
            shown.text.assign(static_cast<size_t>(toDot(static_cast<int>(state.text.size()))), '*');
            shown.caret = toDot(state.caret);
            shown.anchor = state.anchor < 0 ? -1 : toDot(state.anchor);
            UITextInput_ClearHistory(shown);
            return shown;
        };

        auto mouse = c.WidgetInput();
        auto keys = mouse;
        mouse.textEvents.clear();
        mouse.typedCodepoints.clear();
        mouse.pressedEditKeys.clear();
        keys.mouse.leftPressed = keys.mouse.leftReleased = keys.mouse.leftDown = keys.mouse.leftDoubleClicked = false;
        keys.mouse.wheelDelta = 0;
        keys.hitClips.push_back({ 0, 0, 0, 0 });

        UITextInputState shown = dotted();
        shown.focused = c.focus == id && c.Allowed();
        const int caret = shown.caret, anchor = shown.anchor;
        UITextInputHandleInput(shown, mouse, rect, Font(c), c.dt, false, style, *c.theme, false);
        state.focused = shown.focused;
        state.blinkPhase = shown.blinkPhase;
        state.selecting = shown.selecting;
        state.selectionMouseX = shown.selectionMouseX;
        state.selectionMouseY = shown.selectionMouseY;
        if (shown.caret != caret) state.caret = fromDot(shown.caret);
        if (shown.anchor != anchor) state.anchor = shown.anchor < 0 ? -1 : fromDot(shown.anchor);
        UITextInputHandleInput(state, keys, rect, Font(c), 0.f, false, style, *c.theme, false);
        if (c.Allowed() && c.focus == id && !state.focused) c.focus = 0;

        shown = dotted();
        UITextInputAutoScrollToCaret(shown, Font(c), rect, style);
        state.scrollbar = shown.scrollbar;
        UIEmitTextInput(c.draw, shown, Font(c), rect, *c.theme, mouse, style);
    }

    template<class T> std::string Number(T value)
    {
        char text[64];
        if constexpr (std::is_integral_v<T>) std::snprintf(text, sizeof(text), "%d", value);
        else std::snprintf(text, sizeof(text), "%.6g", static_cast<double>(value));
        return text;
    }

    // The number as it is shown: the caller's format, else the plain number.
    template<class T> std::string Shown(T value, const char* format)
    {
        if (!format) return Number(value);
        char text[96];
        if constexpr (std::is_integral_v<T>) std::snprintf(text, sizeof(text), format, value);
        else std::snprintf(text, sizeof(text), format, static_cast<double>(value));
        return text;
    }

    template<class T> T Convert(double value)
    {
        const double low = static_cast<double>((std::numeric_limits<T>::lowest)());
        const double high = static_cast<double>((std::numeric_limits<T>::max)());
        value = (std::max)(low, (std::min)(high, value));
        if constexpr (std::is_integral_v<T>) value = std::round(value);
        return static_cast<T>(value);
    }

    struct DragState
    {
        UITextInputState text;
        bool editing = false;
        std::string boundValue;
        double origin = 0;
        int originX = 0;
    };

    template<class T> bool Drag(UIContextImpl& c, const char* label, T& value, float speed,
        const T* minimum = nullptr, const T* maximum = nullptr, const char* format = nullptr)
    {
        const UIId id = c.owner.GetId(label);
        auto& state = c.owner.GetState<DragState>(id);
        const std::string visible = UIContext::VisibleLabel(label);
        const Rect2D row = c.Allocate(c.Measure(visible).x + 180.f + c.theme->layout.itemGap, Height(c));
        const Rect2D rect = Field(c, row, visible);
        c.Interact(id, rect, state.editing, true);
        const T old = value;
        const std::string boundValue = Number(value);
        if (state.editing && state.boundValue != boundValue)
        {
            state.text.text = boundValue;
            UITextInput_ClearHistory(state.text);
        }
        state.boundValue = boundValue;
        // A Tab or an earlier-submitted widget can move focus before this
        // editor runs. Keep pending text until the settle branch commits it.
        // Input takeover (including popups) cancels instead of committing.
        if (!c.Allowed()) state.editing = false;
        const bool accept = c.focus == id && c.Allowed() && HasNav(c, UINavigationKey::Accept);
        const bool typed = c.focus == id && c.Allowed() &&
            (!c.input->typedCodepoints.empty() || std::any_of(c.input->textEvents.begin(),
                c.input->textEvents.end(), [](const auto& event) {
                    return event.type == UITextInputEvents::EventType::Character;
                }));
        const bool starting = !state.editing && (accept || typed);
        if (starting)
        {
            state.editing = true;
            state.text.text = typed ? "" : Number(value);
            state.text.caret = static_cast<int>(state.text.text.size());
            UITextInput_ClearHistory(state.text);
            state.text.blinkPhase = 0;
        }
        if (state.editing)
        {
            // Accept begins editing on the first press and commits on the next.
            Edit(c, id, state.text, rect, EditStyle(c));
            const bool cancel = HasNav(c, UINavigationKey::Cancel) || HasNav(c, UINavigationKey::Back);
            if (cancel || (accept && !starting) || c.focus != id)
            {
                if (!cancel)
                {
                    char* end = nullptr;
                    const double parsed = std::strtod(state.text.text.c_str(), &end);
                    if (end != state.text.text.c_str() && *end == '\0' && std::isfinite(parsed))
                    {
                        value = Convert<T>(parsed);
                        if (minimum && value < *minimum) value = *minimum;
                        if (maximum && value > *maximum) value = *maximum;
                    }
                }
                state.editing = false;
            }
        }
        else
        {
            if (c.Allowed() && c.active == id && c.input->WasLPressed())
            {
                state.origin = value;
                state.originX = c.input->mouse.pos.x;
            }
            if (c.Allowed() && c.active == id && c.input->IsLDown() && std::isfinite(speed))
                value = Convert<T>(state.origin +
                    (static_cast<double>(c.input->mouse.pos.x) - state.originX) * speed);
            if (c.Allowed() && c.focus == id && std::isfinite(speed))
            {
                double step = speed;
                if constexpr (std::is_integral_v<T>)
                    step = (std::max)(1., std::abs(step));
                if (HasNav(c, UINavigationKey::Left) || c.input->WasKeyPressed(0x25))
                    value = Convert<T>(static_cast<double>(value) - step);
                if (HasNav(c, UINavigationKey::Right) || c.input->WasKeyPressed(0x27))
                    value = Convert<T>(static_cast<double>(value) + step);
            }
            if (minimum && value < *minimum) value = *minimum;
            if (maximum && value > *maximum) value = *maximum;
            c.Chrome(rect);
            const auto& padding = c.theme->button.padding;
            c.Text(UIHelpers_ApplyPadding(rect, UIEdgeSizes(padding.left, 0, padding.right, 0)),
                Shown(value, format), c.focus == id);
        }
        // End() publishes text focus from this frame's submitted items. The
        // activation/commit above can change editing after Interact registered.
        if (!c.items.empty() && c.items.back().id == id)
            c.items.back().text = state.editing;
        return c.Edited(old != value);
    }

    template<class T> bool Slider(UIContextImpl& c, const char* label, T& value, T minimum, T maximum,
        const char* format = nullptr)
    {
        const UIId id = c.owner.GetId(label);
        const std::string visible = UIContext::VisibleLabel(label);
        const Rect2D row = c.Allocate(c.Measure(visible).x + 240.f + c.theme->layout.itemGap, Height(c));
        Rect2D field = Field(c, row, visible);
        const bool showValue = !format || *format;
        const float valueWidth = !showValue ? 0.f : (std::min)(field.width * .3f,
            (std::max)(c.Measure(Shown(minimum, format)).x, c.Measure(Shown(maximum, format)).x) + 12.f);
        const Rect2D valueRect(field.x + field.width - valueWidth, field.y, valueWidth, field.height);
        field.width = (std::max)(0.f, field.width - valueWidth - (showValue ? c.theme->layout.itemGap : 0.f));
        c.Interact(id, field, false, true);
        const T old = value;
        const double range = static_cast<double>(maximum) - minimum;
        const float thumbW = g_screenTheme.sliderThumbWidth > 0 ? g_screenTheme.sliderThumbWidth : 14.f;
        const float thumbH = g_screenTheme.sliderThumbHeight > 0 ? g_screenTheme.sliderThumbHeight : 22.f;
        const float inset = thumbW * .5f + g_screenTheme.sliderThumbCenterInset;
        const float span = (std::max)(0.f, field.width - 2 * inset);
        if (range > 0)
        {
            double next = value;
            if (c.Allowed() && c.active == id && c.input->IsLDown() && span > 0)
            {
                const double t = (std::max)(0., (std::min)(1.,
                    (c.input->mouse.pos.x - field.x - inset) / static_cast<double>(span)));
                next = minimum + t * range;
            }
            if (c.Allowed() && c.focus == id)
            {
                const double step = std::is_integral_v<T> ? (std::max)(1., range / 20.) : range / 20.;
                if (HasNav(c, UINavigationKey::Left) || c.input->WasKeyPressed(0x25)) next -= step;
                if (HasNav(c, UINavigationKey::Right) || c.input->WasKeyPressed(0x27)) next += step;
            }
            value = Convert<T>((std::max)(static_cast<double>(minimum),
                (std::min)(static_cast<double>(maximum), next)));
        }
        const float trackH = g_screenTheme.sliderTrackHeight > 0 ? g_screenTheme.sliderTrackHeight : 6.f;
        const Rect2D track(field.x, field.y + (field.height - trackH) * .5f, field.width, trackH);
        if (!UIChrome_TryDrawSkinned(c.draw, track, g_screenTheme.sliderTrackSkin, UIVisualState::Normal,
            UIDrawLayer::ContentBack))
            UIEmit_StatefulRect(c.draw, track, UIVisualState::Normal, c.theme->scrollbar.trackColors,
                c.theme->scrollbar.borderThickness, UIDrawLayer::ContentBack, 0, UIDrawLayer::ContentFront, 0);
        const double t = range > 0 ? (std::max)(0., (std::min)(1., (static_cast<double>(value) - minimum) / range)) : 0.;
        const Rect2D thumb(field.x + inset + static_cast<float>(t) * span - thumbW * .5f,
            field.y + (field.height - thumbH) * .5f, thumbW, thumbH);
        if (!UIChrome_TryDrawSkinned(c.draw, thumb, g_screenTheme.sliderThumbSkin, Visual(c), UIDrawLayer::ContentFront, 1))
            UIEmit_StatefulRect(c.draw, thumb, Visual(c), c.theme->scrollbar.thumbColors,
                c.theme->scrollbar.borderThickness, UIDrawLayer::ContentFront, 1, UIDrawLayer::ContentFront, 2);
        if (showValue)
            c.Text(valueRect, Shown(value, format));
        return c.Edited(old != value);
    }
}

Vec2 UIContextImpl::Measure(const std::string& text) const
{
    return Vec2(Font_MeasureTextWidthScaled(Font(*this), text.c_str(), theme->textScale),
        Font_MeasureTextHeightScaled(Font(*this), text.c_str(), theme->textScale));
}

void UIContextImpl::Text(const Rect2D& rect, const std::string& text, bool selected)
{
    auto style = UIHelpers_MakeTextStyle(UITextRole::Body,
        Disabled() ? theme->disabledText : selected ? theme->button.colors.selectedText : theme->bodyText,
        UITextAlign::Left, UITextVAlign::Middle, theme->textScale, UI_TEXT_CLIP);
    draw.AddText(rect, text, style);
}

void UIContextImpl::Chrome(const Rect2D& rect, bool selected)
{
    const auto visual = Visual(*this, selected);
    if (!UIChrome_TryDrawSkinned(draw, rect, g_screenTheme.buttonSkin, visual, UIDrawLayer::ContentBack))
    {
        if (theme->button.colors.FillFor(visual).a > 0.f)
            draw.AddRect(rect, theme->button.colors.FillFor(visual), UIDrawLayer::ContentBack, 0,
                theme->button.cornerRadii.topLeft);
        if (theme->button.borderThickness > 0.f)
            draw.AddBorder(rect, theme->button.colors.BorderFor(visual), theme->button.borderThickness,
                UIDrawLayer::ContentFront, 0, theme->button.cornerRadii.topLeft);
    }
}

UIInputState UIContextImpl::WidgetInput() const
{
    UIInputState result = input ? *input : UIInputState{};
    result.inputConsumed = !Allowed();
    if (result.inputConsumed || !PointerAllowed())
    {
        result.mouse.leftPressed = false;
        result.mouse.leftReleased = false;
        result.mouse.leftDown = false;
        result.mouse.rightPressed = false;
        result.mouse.wheelDelta = 0;
        // Hover-driven cursors and scrollbars must respect window ownership
        // while the focused editor can still consume keyboard input.
        result.hitClips.push_back({0, 0, 0, 0});
    }
    return result;
}

bool UIContext::Button(const char* label)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    auto& c = *impl_;
    const auto text = VisibleLabel(label);
    const auto& p = c.theme->button.padding;
    const Rect2D rect = c.Allocate(c.Measure(text).x + p.left + p.right, Height(c));
    const bool clicked = c.Interact(GetId(label), rect);
    c.Chrome(rect);
    auto style = UIHelpers_MakeTextStyle(UITextRole::Body, c.theme->button.colors.TextFor(Visual(c)),
        UITextAlign::Center, UITextVAlign::Middle, c.theme->textScale, UI_TEXT_CLIP);
    c.draw.AddText(rect, text, style);
    return clicked;
}

bool UIContext::RepeatButton(const char* label)
{
    struct Held { float time = 0.f, next = 0.f; };
    const bool chosen = Button(label);
    auto& c = *impl_;
    auto& held = GetState<Held>(c.lastId);
    if (c.active != c.lastId)   // not held by the mouse: the keyboard, or a press too short to see
        return chosen && (!c.input->mouse.leftReleased || c.items.back().tapped);
    if (IsItemActivated())
    {
        held.time = 0.f;
        held.next = .4f;
        return true;
    }
    if (c.hot != c.lastId) return false;   // dragged off it: pause
    held.time += c.dt;
    if (held.time < held.next) return false;
    held.next = (std::max)(held.next + .08f, held.time);   // once a frame at most, also when frames are slow
    return true;
}

bool UIContext::Checkbox(const char* label, bool& value)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    auto& c = *impl_;
    const auto text = VisibleLabel(label);
    const float height = Height(c);
    const Rect2D rect = c.Allocate(height + 8.f + c.Measure(text).x, height);
    const bool changed = c.Interact(GetId(label), rect);
    if (c.Edited(changed)) value = !value;
    const Rect2D icon(rect.x, rect.y, (std::min)(height, rect.width), height);
    const auto vs = Visual(c);
    if (!UIChrome_TryDrawSkinned(c.draw, icon, g_screenTheme.checkboxFrameSkin, vs, UIDrawLayer::ContentBack))
        UIEmit_StatefulRect(c.draw, icon, vs, c.theme->button.colors, c.theme->button.borderThickness,
            UIDrawLayer::ContentBack, 0, UIDrawLayer::ContentFront, 0);
    if (value)
    {
        const Rect2D tick = UIHelpers_InsetRect(icon, height * .25f);
        if (!UIChrome_TryDrawSkinned(c.draw, tick, g_screenTheme.checkboxCheckSkin,
            UIVisualState::Normal, UIDrawLayer::ContentFront, 1))
            c.draw.AddRect(tick, c.theme->button.colors.TextFor(vs), UIDrawLayer::ContentFront, 1);
    }
    c.Text(Rect2D(rect.x + height + 8.f, rect.y, (std::max)(0.f, rect.width - height - 8.f), rect.height), text);
    return changed;
}

bool UIContext::SliderFloat(const char* label, float& value, float min, float max, const char* format)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    return Slider(*impl_, label, value, min, max, format);
}
bool UIContext::SliderInt(const char* label, int& value, int min, int max, const char* format)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    return Slider(*impl_, label, value, min, max, format);
}
bool UIContext::DragFloat(const char* label, float& value, float speed)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    return Drag(*impl_, label, value, speed);
}
bool UIContext::DragInt(const char* label, int& value, float speed)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    return Drag(*impl_, label, value, speed);
}

bool UIContext::DragFloat(const char* label, float& value, float speed, float min, float max, const char* format)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    return Drag(*impl_, label, value, speed, &min, &max, format);
}
bool UIContext::DragInt(const char* label, int& value, float speed, int min, int max, const char* format)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    return Drag(*impl_, label, value, speed, &min, &max, format);
}

bool UIContext::InputText(const char* label, std::string& value)
{
    return InputTextWithHint(label, nullptr, value);
}

bool UIContext::InputTextWithHint(const char* label, const char* hint, std::string& value)
{
    return InputText(label, value, 0u, hint);
}

bool UIContext::InputText(const char* label, std::string& value, unsigned flags, const char* hint)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    auto& c = *impl_;
    const UIId id = GetId(label);
    auto& state = GetState<UITextInputState>(id);
    const auto text = VisibleLabel(label);
    const Rect2D row = c.Allocate(c.Measure(text).x + 240.f + c.theme->layout.itemGap, Height(c));
    const Rect2D rect = Field(c, row, text);
    c.Interact(id, rect, true);
    if (state.text != value)
    {
        state.text = value;
        state.caret = (std::min)(state.caret, static_cast<int>(value.size()));
        UITextInput_ClearHistory(state);
    }
    // Asked before Edit, which can give the focus away.
    const bool enter = c.focus == id && c.Allowed() && (HasNav(c, UINavigationKey::Accept) ||
        c.input->WasKeyPressed(UIEditKey::Enter) || std::any_of(c.input->textEvents.begin(), c.input->textEvents.end(),
            [](const auto& event) { return event.type == UITextInputEvents::EventType::EditKey && event.value == UIEditKey::Enter; }));
    if (enter)
        c.submittedId = id;
    const UITextInputStyle fieldStyle = WithFlags(EditStyle(c), flags);
    if ((flags & UIField_Password) && !c.Disabled()) EditSecret(c, id, state, rect, fieldStyle);
    else Edit(c, id, state, rect, fieldStyle);
    if (hint && *hint && state.text.empty())
    {
        const float inset = UITextInput_InsetX(EditStyle(c), rect);
        const auto grey = UIHelpers_MakeTextStyle(UITextRole::Body, c.theme->disabledText,
            UITextAlign::Left, UITextVAlign::Middle, c.theme->textScale, UI_TEXT_CLIP);
        c.draw.AddText(Rect2D(rect.x + inset, rect.y, (std::max)(0.f, rect.width - 2 * inset), rect.height), hint, grey);
    }
    const bool edited = state.text != value;
    value = state.text;
    return c.Edited(edited);
}

bool UIContext::InputTextMultiline(const char* label, std::string& value, Vec2 size, unsigned flags)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    auto& c = *impl_;
    const UIId id = GetId(label);
    auto& state = GetState<UITextInputState>(id);

    // Caption on its own row above the box (a side label would eat width).
    const auto text = VisibleLabel(label);
    if (!text.empty())
    {
        const auto measured = c.Measure(text);
        c.Text(c.Allocate(measured.x, (std::max)(measured.y, c.theme->row.height)), text);
    }

    // Negative width fills the container; the box is exactly the rect the
    // editor draws its frame, scrollbar and wrapped text into.
    const Rect2D rect = c.Allocate(size.x, size.y > 0.f ? size.y : 120.f);
    c.Interact(id, rect, true);
    if (state.text != value)
    {
        state.text = value;
        state.caret = (std::min)(state.caret, static_cast<int>(value.size()));
        UITextInput_ClearHistory(state);
    }

    UITextInputStyle style;
    style.labelScale = c.theme->textScale;
    style.multiline = true;
    style.showPrompt = false;
    Edit(c, id, state, rect, WithFlags(style, flags & ~static_cast<unsigned>(UIField_Password)));

    const bool changed = state.text != value;
    value = state.text;
    return c.Edited(changed);
}

void UIContext::Label(const char* label)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    auto& c = *impl_;
    const auto text = VisibleLabel(label);
    const auto size = c.Measure(text);
    const Rect2D rect = c.Allocate(size.x, (std::max)(size.y, c.theme->row.height));
    c.lastId = GetId(label);
    c.Text(rect, text);
}

bool UIContext::Selectable(const char* label, bool selected)
{
    return SelectableText(label, VisibleLabel(label).c_str(), selected);
}

bool UIContext::SelectableText(const char* label, const char* shown, bool selected)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    auto& c = *impl_;
    const std::string text = shown ? shown : "";
    const auto& p = c.theme->button.padding;
    const Rect2D rect = c.Allocate(c.Measure(text).x + p.left + p.right, Height(c));
    const bool clicked = c.Interact(GetId(label), rect);
    UIEmit_StatefulRect(c.draw, rect, Visual(c, selected), c.theme->row.colors, c.theme->row.borderThickness,
        UIDrawLayer::ContentBack, 0, UIDrawLayer::ContentFront, 0);
    const Rect2D inner = UIHelpers_ApplyPadding(rect, UIEdgeSizes(p.left, 0, p.right, 0));
    c.Text(inner, inner.width > 0.f ? ShortenText(text.c_str(), inner.width + .5f) : text, selected);
    return clicked;
}

void UIContext::Separator()
{
    UIContextImpl::InspectionScope inspection(*impl_, "Separator");
    auto& c = *impl_;
    const float thickness = (std::max)(1.f, c.theme->panel.separatorThickness);
    SetNextItemWidth(-1.f);
    const Rect2D rect = c.Allocate(-1.f, thickness);
    c.lastId = 0;
    c.draw.AddRect(rect, c.theme->separatorColor);
}
