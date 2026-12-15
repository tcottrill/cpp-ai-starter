// SPDX-License-Identifier: MIT
#pragma once

#include "ui_draw.h"
#include "ui_navigation_events.h"
#include <any>
#include <memory>
#include <typeinfo>
#include <unordered_map>
#include <vector>

struct UIInputState;
struct UIFontSet;
struct UIContextImpl;
class UIInspector;
using UIId = uint64_t;

enum UIWindowFlags : unsigned
{
    UIWindow_Movable = 1u << 0,
    UIWindow_Resizable = 1u << 1,
    UIWindow_Collapsible = 1u << 2,
    UIWindow_NoTitleBar = 1u << 3,
    UIWindow_AutoSize = 1u << 4,
    UIWindow_NoSavedLayout = 1u << 5,
    UIWindow_CloseButton = 1u << 6
};

// Immediate UI state belongs to the context. Values passed to controls remain
// application data; callers never need to retain widget implementation structs.
class UIContext
{
public:
    UIContext();
    ~UIContext();
    UIContext(const UIContext&) = delete;
    UIContext& operator=(const UIContext&) = delete;
    void Bind(UIInputState& input, UITheme& theme, UIFontSet& fonts);
    // Merge UIInputState::actionNav (ui_* actions) with the raw navigation keys.
    // Default on. Off = raw navigation keys only.
    void SetActionNavigation(bool enabled);
    void SetInspector(UIInspector* inspector);
    void Begin(float dt);
    void End();
    UIDrawList& DrawList();
    UIId GetId(const char* label) const;
    static std::string VisibleLabel(const char* label);
    void PushId(const char* value);
    void PushId(int value);
    void PushId(const void* value);
    void PopId();
    template<class T> T& GetState(UIId id)
    {
        auto& entry = states_[id];
        entry.touched = frame_;
        // Two widgets sharing a label can ask for different state types under
        // one ID; replace the entry rather than throwing bad_any_cast.
        if (!entry.value.has_value() || entry.value.type() != typeid(T))
        {
            entry.value.emplace<T>();
            entry.persistent = false;
        }
        return std::any_cast<T&>(entry.value);
    }
    size_t StateCount() const { return states_.size(); }
    UIId HotId() const;
    UIId ActiveId() const;
    UIId FocusedId() const;
    bool HasTextFocus() const;
    void SetFocus(UIId id);
    // An adapter can supply held semantic keys (keyboard or controller).
    void SetHeldNavigation(const std::vector<UINavigationKey>& keys);

    bool Button(const char* label);
    bool Checkbox(const char* label, bool& value);
    bool SliderFloat(const char* label, float& value, float min, float max);
    bool SliderInt(const char* label, int& value, int min, int max);
    bool DragFloat(const char* label, float& value, float speed = 1.f);
    bool DragInt(const char* label, int& value, float speed = 1.f);
    bool InputText(const char* label, std::string& value);
    // Wrapped, scrollable multi-line editor with the shared selection,
    // clipboard and undo. Visible label (if any) sits on the row above.
    // size.x < 0 fills the container width; size.y <= 0 uses 120.
    bool InputTextMultiline(const char* label, std::string& value, Vec2 size = Vec2(-1.f, 120.f));
    void Label(const char* label);
    bool Selectable(const char* label, bool selected = false);
    void Separator();

    bool CollapsingHeader(const char* label, bool defaultOpen = false);
    bool TreeNode(const char* label);
    void TreePop();
    bool BeginCombo(const char* label, const char* preview);
    void EndCombo();
    bool Combo(const char* label, int& index, const std::vector<std::string>& items);
    bool BeginListBox(const char* label, Vec2 size);
    void EndListBox();
    // Submit consecutive indices inside a list box. Selection belongs to the
    // caller; the context keeps only the range anchor. Results are sorted.
    bool MultiSelect(const char* label, int index, std::vector<int>& selection);
    bool RadioButton(const char* label, int& value, int buttonValue);
    bool BeginTabBar(const char* id);
    void SelectTab(const char* id,const char* item);
    bool BeginTabItem(const char* label);
    void EndTabItem();
    void EndTabBar();
    void ProgressBar(float fraction, Vec2 size = Vec2(-1.f, 0.f), const char* overlay = nullptr);
    void SetItemTooltip(const char* text);
    void Image(UITextureId texture, Vec2 size, Vec4 uv = Vec4(0, 0, 1, 1),
        Vec4 tint = Vec4(1, 1, 1, 1));
    bool ImageButton(const char* id, UITextureId texture, Vec2 size,
        Vec4 uv = Vec4(0, 0, 1, 1), Vec4 tint = Vec4(1, 1, 1, 1));
    // A rectangle the caller draws into (through DrawList) and that reports the
    // pointer: for editors that drag things around inside it. `mouse` is the pointer
    // position in canvas pixels. pressed is true on the frame the button went down
    // inside the rectangle, held while that press continues (also outside the
    // rectangle), released on the frame it ends.
    struct PointerArea
    {
        Rect2D rect;
        Vec2 mouse;
        bool hovered = false, pressed = false, held = false, released = false;
    };
    PointerArea PointerSurface(const char* id, Vec2 size);

    // Stateful window ownership is resolved at Begin from last frame's visible
    // windows, before any controls submit. A new/reappearing window draws
    // immediately and starts accepting input on its next consecutive frame.
    bool BeginWindow(const char* id, const Rect2D& rect, unsigned flags = 0);
    // Always pair with EndWindow, including when false (collapsed).
    // Submit body controls only when BeginWindow returns true.
    void EndWindow();
    void SetNextWindowRect(const Rect2D& rect);
    void SetNextWindowMinSize(Vec2 size);
    Rect2D WindowRect(const char* id) const;
    Rect2D CurrentWindowRect() const;
    void SetModalWindow(const char* id);
    bool IsWindowCollapsed(const char* id) const;
    // Set before first use. Default is ui_layout.json in the executable cwd.
    // FlushLayout retries a failed atomic write; destruction also flushes.
    void SetLayoutPath(const std::string& path);
    bool FlushLayout();
    bool BeginChild(const char* id, Vec2 size);
    void EndChild();
    void BeginRegion(const Rect2D& clip);
    void EndRegion();
    float CurrentScrollY() const;
    void SameLine(float spacing = -1.f);
    void Spacing(float pixels = -1.f);
    void Indent(float pixels = 20.f);
    void Unindent(float pixels = 20.f);
    void SetNextItemWidth(float width);
    void SetNextItemRect(const Rect2D& rect);
    void ReportItemRect(const Rect2D& rect);
    void SetCanvasSize(Vec2 size);
    // The canvas size set by SetCanvasSize (1920x1080 until then).
    Vec2 CanvasSize() const;
    void RaiseWindow(const char* id);
    void CancelWindowInteraction(const char* id);
    void SetInteractionEnabled(bool enabled);
    bool InteractionEnabled() const;
    // Fixed width for the inline labels of fields (sliders, drags, inputs) so
    // a form's controls line up. 0 = measured per label (the default).
    void PushLabelWidth(float width);
    void PopLabelWidth();
    // Size of a label's visible text in the context's font (measure == draw).
    Vec2 CalcTextSize(const char* label) const;
    void BeginColumns(int count, const float* widths = nullptr);
    void NextColumn();
    void EndColumns();
    Rect2D LastItemRect() const;
    UIId LastItemId() const;
    struct ListClipper { int begin = 0, end = 0; };
    // Advances to the first visible row. EndList accounts for skipped tail rows.
    ListClipper ClipList(int count, float rowHeight);
    void EndList(int count, float rowHeight);

    void OpenPopup(UIId id);
    bool BeginPopup(UIId id);
    bool BeginPopupModal(UIId id, const char* title);
    void EndPopup();
    bool BeginPopupContextItem(const char* id = "context");
    void CloseCurrentPopup();
    bool IsPopupOpen(UIId id) const;
    size_t PopupCount() const;
    bool BeginMenuBar();
    void EndMenuBar();
    bool BeginMenu(const char* label);
    void EndMenu();
    bool MenuItem(const char* label, const char* shortcutText = "", bool checked = false);
    bool MenuRadioItem(const char* label, const char* shortcutText, bool selected);

private:
    friend struct UIContextImpl;
    struct Entry { std::any value; uint64_t touched = 0; bool persistent = false; };
    std::unordered_map<UIId, Entry> states_;
    uint64_t frame_ = 0;
    std::unique_ptr<UIContextImpl> impl_;
};
