// SPDX-License-Identifier: MIT
#pragma once
#include "ui_context.h"
#include "ui_draw_order.h"
#include "ui_input.h"
#include "winfont_textbox.h"
#include "ui_scrollbar.h"
#include "ui_navigation_repeat.h"
#include "ui_tooltip.h"
#include "ui_inspector.h"
#include "ui_widgets.h"   // UIChrome_TryDrawSkinned (window art)
#include <unordered_set>

// Window art: ScreenTheme::windowSkin, windowTitleSkin and popupSkin (see screen_theme.h).
// A slot that is off, or whose art cannot be found, draws nothing here and the caller
// draws what it always drew.
inline bool UIWindowArt_Usable(const UIChromeSkin& skin)
{
    UIAtlasRegion region;
    return skin.enabled && UIChrome_FindBaseRegion(skin, region);
}
// windowSkin.contentInset, added to the inner padding of a window (and of a modal) on all four sides.
inline float UIWindowArt_Inset()
{
    const UIChromeSkin& skin = g_screenTheme.windowSkin;
    return skin.contentInset > 0 && UIWindowArt_Usable(skin) ? (float)skin.contentInset : 0.f;
}
inline UIEdgeSizes UIWindowArt_Padding(const UITheme& theme)
{
    UIEdgeSizes padding = theme.panel.innerPadding;
    const float inset = UIWindowArt_Inset();
    padding.left += inset; padding.top += inset; padding.right += inset; padding.bottom += inset;
    return padding;
}
// Draw the art of one part; each returns true when it drew (the caller then skips the colours).
inline bool UIWindowArt_DrawBody(UIDrawList& draw, const Rect2D& rect, bool focused)
{
    return UIChrome_TryDrawSkinned(draw, rect, g_screenTheme.windowSkin,
        focused ? UIVisualState::Selected : UIVisualState::Normal, UIDrawLayer::PanelBack);
}
inline bool UIWindowArt_DrawTitle(UIDrawList& draw, const Rect2D& strip, bool focused)
{
    return UIChrome_TryDrawSkinned(draw, strip, g_screenTheme.windowTitleSkin,
        focused ? UIVisualState::Selected : UIVisualState::Normal, UIDrawLayer::PanelChrome);
}
inline bool UIWindowArt_DrawPopup(UIDrawList& draw, const Rect2D& rect)
{
    return UIChrome_TryDrawSkinned(draw, rect, g_screenTheme.popupSkin, UIVisualState::Normal, UIDrawLayer::PanelBack);
}

struct UIContextImpl
{
    UIContext& owner;
    UIInspector* inspector = nullptr;
    UIInputState* input = nullptr;
    UITheme* theme = nullptr;
    UIFontSet* fonts = nullptr;
    bool actionNav = true;
    UIDrawList draw;
    UITooltipContext tooltip;
    float dt = 0.f;
    UIId hot = 0, active = 0, focus = 0, lastId = 0;
    Rect2D last;
    Vec2 canvasSize{1920.f,1080.f};
    Rect2D nextItemRect;
    bool nextItemRectSet = false;
    bool interactionEnabled = true;
    std::vector<UIId> ids{14695981039346656037ull};
    struct Item { UIId id, scope; Rect2D rect; bool text; bool horizontal = false; bool vertical = false; UIId window = 0;
        bool skipNav = false;        // disabled, or a grip: never reached by the keyboard
        bool sealed = false, engaged = false, edited = false, pendingEdit = false, tapped = false;
    };
    std::vector<Item> previous, items;
    std::vector<UINavigationKey> held, nav;
    UINavigationRepeat repeat;
    UIId scope = 0;
    struct Layout {
        Rect2D bounds, last;
        float x = 0, y = 0, rowBottom = 0, indent = 0, nextWidth = 0;
        float contentTop = 0, scroll = 0;
        float naturalRight = 0;      // widest item's natural (unstretched) right edge
        UIId id = 0, previousScope = 0;
        bool child = false, popup = false;
        bool clipped = false;        // pushed clipRect onto the draw list
        Rect2D clipRect;
        size_t drawStart = 0;        // popup: first command, for the hidden measuring frame
        bool hidden = false;
        UIId window = 0, previousWindow = 0;
        bool windowBody = false;
        UIId inspectionWindow = 0;
        bool savedMenuBar = false;
        std::vector<UIRect> savedInputClips;
        std::vector<Rect2D> suspendedDrawClips;
        std::vector<float> columns;
        int column = 0;
        float columnsTop = 0, columnsBottom = 0;
    };
    std::vector<Layout> layouts;
    std::vector<UIId> listBoxes;
    struct TabFrame
    {
        UIId id = 0, itemId = 0;
        Rect2D strip, itemRect;
        float nextX = 0, contentY = 0, contentBottom = 0;
        bool itemOpen = false;
    };
    std::vector<TabFrame> tabBars;
    struct MultiSelection
    {
        bool enabled = false, clipped = false;
        int anchor = -1, count = 0, submittedCount = 0, pending = -1;
        float stride = 0.f;
        std::vector<std::pair<UIId, int>> rows;
    };
    struct Child { UIScrollbarState bar; float height = 0; MultiSelection multi; };
    struct Window
    {
        Rect2D rect;
        // The rectangle the program or the user gave it, before a small canvas squeezed it,
        // and the canvas it was last fitted to: when the canvas changes (the program's
        // window was resized, the UI scale changed) the fit starts from `wanted` again.
        Rect2D wanted;
        Vec2 fittedTo{ 0.f, 0.f };
        Vec2 minimum{ 0.f, 0.f };
        float titleWidth = 0.f;
        uint64_t submitted = 0;
        uint32_t rank = 0;
        unsigned flags = 0;
        bool initialized = false, collapsed = false, inputReady = false;
        bool defaultFocusGiven = false;
    };
    std::vector<UIId> windows;
    UIId currentWindow = 0, pointerWindow = 0, focusedWindow = 0;
    UIId modalWindow = 0, modalRestoreFocus = 0, modalRestoreWindow = 0;
    UIId draggingWindow = 0;
    int resizeEdges = 0;
    Vec2 dragMouse;
    Rect2D dragRect;
    // Ordinary stacking scopes use the low half (submission sequence).
    // Window ranks use the high half, so legacy controls cannot interleave
    // with a window that happens to have the same focus rank.
    uint32_t windowRank = kUIDrawWindowRankBase;
    bool nextWindowRectSet = false, nextWindowMinSet = false;
    Rect2D nextWindowRect;
    Vec2 nextWindowMin;
    std::string layoutPath = "ui_layout.json";
    std::string layoutError;
    bool layoutLoaded = false, layoutDirty = false;
    float layoutIdle = 0.f;
    struct SavedWindow { Rect2D rect; bool collapsed = false; };
    std::unordered_map<UIId, SavedWindow> savedWindows;
    struct Popup {
        UIId id = 0, parent = 0, restoreFocus = 0;
        Rect2D rect, anchor;
        uint64_t opened = 0, submitted = 0;
        bool modal = false;
        Vec2 content{ 0.f, 0.f };    // measured by the previous EndPopup
        bool measured = false;
        bool defaultFocusGiven = false;
        UIId menuBar = 0;            // opened from this menu bar
    };
    std::vector<Popup> popups;
    std::vector<UIId> popupScopes;
    bool consumed = false, menuBar = false;
    UIId menuBarId = 0;
    Rect2D mainMenuRect;
    uint64_t mainMenuFrame = 0;
    std::vector<bool> disabledScopes;
    int disabledDepth = 0;
    bool focusNext = false;
    std::vector<std::pair<uint32_t, uint32_t>> askedKeys, lastAskedKeys;   // Shortcut: key, modifiers
    float nextWindowOpacity = 1.f;
    bool revealFocus = false;        // the keyboard moved the focus: scroll to the widget
    const char* itemLabel = nullptr; // of the widget being submitted
    std::unordered_map<UIId, uint64_t> seenIds;   // the frame each id was last submitted in
    std::unordered_set<UIId> reportedIds;
    size_t duplicates = 0, lastDuplicates = 0;
    bool markDuplicates = false;
    UIId submittedId = 0;
    bool* windowOpen = nullptr;      // BeginWindow's X, taken by BeginStatefulWindow
    struct TableState
    {
        std::vector<float> natural, user;
        float scroll = 0.f, grabX = 0.f, grabA = 0.f, grabB = 0.f;
    };
    struct TableFrame
    {
        UIId id = 0;
        unsigned flags = 0;
        std::vector<char> sortable;
        float height = 0, gutter = 0, clipRow = 0, clipEnd = -1;
        bool bodyOpen = false;
        Vec4 rowFill{ 0.f, 0.f, 0.f, 0.f };
        bool fill = true, resolved = false, rowOpen = false, cellOpen = false, headerRow = false, hasHeader = false;
        float x = 0, top = 0, width = 0, y = 0, rowTop = 0, rowBottom = 0, headerBottom = 0, total = 0;
        int count = 0, column = -1, row = 0;
        std::vector<std::string> labels;
        std::vector<float> asked, widths, natural;
    };
    std::vector<TableFrame> tables;
    float listOrigin = 0.f;
    std::vector<float> labelWidths;  // PushLabelWidth stack, cleared each Begin
    explicit UIContextImpl(UIContext& c) : owner(c) {}
    Rect2D Allocate(float width, float height);
    bool Disabled() const { return disabledDepth > 0; }
    bool Allowed(bool evenDisabled = false) const;
    bool PointerAllowed() const;
    Window* FindWindow(UIId id);
    const Window* FindWindow(UIId id) const;
    void PrepareWindows();
    void LoadLayout();
    void DirtyLayout();
    bool BeginStatefulWindow(const char* id, const Rect2D& rect, unsigned flags);
    void EndStatefulWindow();
    bool Hover(const Rect2D& rect, bool evenDisabled = false) const;
    static uint32_t Rank(const Window& window) { return window.rank + (window.flags & UIWindow_OnTop ? 0x40000000u : 0u); }
    const Item* Nearest(const Item& from, UINavigationKey key, const std::vector<UIId>& among) const;
    void ReleaseShortcutKeys(std::vector<UINavigationKey>& heldKeys);
    float RightEdge() const;
    float MenuTop() const { return mainMenuFrame && mainMenuFrame + 1 >= owner.frame_ ? mainMenuRect.height : 0.f; }
    // Item state (IsItem...).
    const Item* CurrentItem() const;
    const Item* PreviousItem(UIId id) const;
    bool Engaged(const Item& item) const { return active == item.id || (item.text && focus == item.id); }
    void SealItem();
    void NoteId(UIId id, const Rect2D& rect);   // looks for a second widget with the id
    bool Edited(bool changed);                        // notes a changed value on the last widget and returns it
    void GripInteract(UIId id, const Rect2D& rect);   // Interact that leaves the focus alone
    void TextBlock(const char* text, const Vec4& color, bool wrap, float wrapWidth);
    bool Interact(UIId id, const Rect2D& rect, bool text = false, bool horizontal = false, bool vertical = false);
    Vec2 Measure(const std::string& text) const;
    void Text(const Rect2D& rect, const std::string& text, bool selected = false);
    void Chrome(const Rect2D& rect, bool selected = false);
    UIInputState WidgetInput() const;
    void Navigate();
    void PrepareMultiSelect(Child& state, float viewHeight);
    void RevealMultiSelect(Child& state, float viewHeight);
    Popup* FindPopup(UIId id);
    void Place(Popup& popup) const;
    void ReportNaturalRight(float right);
    void CloseFrom(size_t index);
    bool BeginPopup(UIId id, bool modal, const char* title);
    void InspectChrome(const char* label, UIId id, const Rect2D& rect, size_t first, UIId windowId, UIId navScope)
    {
        if (!inspector || !inspector->Enabled() || inspector->Frozen()) return;
        if (!windowId)
            for (const auto& layout : layouts)
                if (layout.inspectionWindow)
                    windowId = layout.inspectionWindow;
        UIInspectionItem item;
        item.id = id;
        item.label = UIContext::VisibleLabel(label);
        item.rect = rect;
        item.window = windowId;
        item.navScope = navScope;
        item.first = first;
        item.end = draw.Size();
        const auto state = owner.states_.find(id);
        item.stateType = state == owner.states_.end() ? "none" : state->second.value.type().name();
        item.hot = hot == id;
        item.active = active == id;
        item.focused = focus == id;
        inspector->Record(std::move(item), &draw);
    }
    struct InspectionScope
    {
        UIContextImpl& context;
        const char* label;
        UIId id = 0, window = 0, scope = 0;
        size_t start = 0;
        bool enabled = false;
        InspectionScope(UIContextImpl& c, const char* name) : context(c), label(name)
        {
            c.itemLabel = name;
            enabled = c.inspector && c.inspector->Enabled() && !c.inspector->Frozen();
            if (!enabled) return;
            id = c.owner.GetId(name);
            window = c.currentWindow;
            if (!window)
                for (const auto& layout : c.layouts)
                    if (layout.inspectionWindow) window = layout.inspectionWindow;
            scope = c.scope;
            start = c.draw.Size();
        }
        ~InspectionScope()
        {
            if (!enabled) return;
            UIInspectionItem item;
            item.id = id;
            item.label = UIContext::VisibleLabel(label);
            item.rect = context.last;
            item.window = window;
            item.navScope = scope;
            item.first = start;
            item.end = context.draw.Size();
            item.hot = context.hot == id;
            item.active = context.active == id;
            item.focused = context.focus == id;
            const auto state = context.owner.states_.find(id);
            item.stateType = state == context.owner.states_.end() ? "none" : state->second.value.type().name();
            context.inspector->Record(std::move(item), &context.draw);
        }
    };
};
