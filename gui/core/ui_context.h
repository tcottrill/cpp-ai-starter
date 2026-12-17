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
    UIWindow_CloseButton = 1u << 6,
    UIWindow_NoBackground = 1u << 7,    // no panel fill, art or border: only the contents are drawn
    UIWindow_NoInput = 1u << 8,         // clicks go to what is behind it; the keyboard skips it
    UIWindow_OnTop = 1u << 9            // in front of every window without this flag
};

enum UIFieldFlags : unsigned
{
    UIField_ReadOnly = 1u << 0,         // select and copy only
    UIField_Password = 1u << 1,         // shown as dots, cannot be copied
    UIField_Integer = 1u << 2,          // digits and a minus sign
    UIField_Decimal = 1u << 3           // digits, minus and a point
};

enum UITableFlags : unsigned
{
    UITable_Borders = 1u << 0,          // a frame, and lines between columns and rows
    UITable_RowBackground = 1u << 1,    // every second row is tinted
    UITable_Resizable = 1u << 2,        // drag a column's edge (in the header row when there is one)
    UITable_ScrollX = 1u << 3           // columns keep their widths; a bar scrolls them when they do not fit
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
    // True at the press and again and again while it is held: volume up, next frame.
    bool RepeatButton(const char* label);
    bool Checkbox(const char* label, bool& value);
    // format: a printf format for the number shown, with one conversion for a double
    // (SliderFloat, DragFloat: "%.2f s") or an int (SliderInt, DragInt: "%+d ms").
    // nullptr: the plain number. "": no number.
    bool SliderFloat(const char* label, float& value, float min, float max, const char* format = nullptr);
    bool SliderInt(const char* label, int& value, int min, int max, const char* format = nullptr);
    bool DragFloat(const char* label, float& value, float speed = 1.f);
    bool DragInt(const char* label, int& value, float speed = 1.f);
    // The same kept to min .. max, typed numbers included.
    bool DragFloat(const char* label, float& value, float speed, float min, float max, const char* format = nullptr);
    bool DragInt(const char* label, int& value, float speed, int min, int max, const char* format = nullptr);
    bool InputText(const char* label, std::string& value);
    // hint: grey text shown while the field is empty. Enter: see IsItemSubmitted.
    bool InputTextWithHint(const char* label, const char* hint, std::string& value);
    // flags: UIFieldFlags.
    bool InputText(const char* label, std::string& value, unsigned flags, const char* hint = nullptr);
    // Wrapped, scrollable multi-line editor with the shared selection,
    // clipboard and undo. Visible label (if any) sits on the row above.
    // size.x < 0 fills the container width; size.y <= 0 uses 120.
    bool InputTextMultiline(const char* label, std::string& value, Vec2 size = Vec2(-1.f, 120.f),
        unsigned flags = 0);
    void Label(const char* label);
    bool Selectable(const char* label, bool selected = false);
    // A row whose text is shown as it is, for names that come from outside (a file name
    // may hold "##"). id identifies it, with PushId around a list as usual.
    bool SelectableText(const char* id, const char* text, bool selected = false);
    void Separator();
    // A line with a title in it.
    void SeparatorText(const char* label);

    // Plain text, drawn exactly as given: "##" is not special and a newline starts a new
    // line. Nothing here interacts. (Label is the older one-line form that hides "##...".)
    void Text(const char* text);
    void TextDisabled(const char* text);
    void TextColored(const Vec4& color, const char* text);   // linear colour, as in a theme
    // Breaks lines at spaces (a word longer than a line is cut) at wrapWidth, or at the
    // right edge of the window, child, column or cell when it is 0. In a popup or an
    // auto-sized window, which takes its width from its contents, 0 asks for up to 480.
    void TextWrapped(const char* text, float wrapWidth = 0.f);
    // What to leave out of a text that is too long: its end, or its start (a path, where the
    // file name matters most). "..." stands in its place.
    enum class Shorten { End, Start };
    // One line kept to `width` (0: to the right edge), shortened when it does not fit.
    // Returns true when something was left out, to offer a tooltip with the whole text.
    bool TextShortened(const char* text, float width = 0.f, Shorten part = Shorten::End);
    // The shortened text itself, for your own drawing.
    std::string ShortenText(const char* text, float width, Shorten part = Shorten::End) const;

    // Widgets up to EndDisabled are drawn in the theme's disabled look and take no pointer,
    // keyboard or controller input; a focused one loses the focus. Scrolling still works.
    // Scopes nest: inside a disabled scope BeginDisabled(false) does not enable anything.
    void BeginDisabled(bool disabled = true);
    void EndDisabled();

    // ---- Questions about the last widget, asked right after it ----
    // The pointer is over it and the window under the pointer is its own. Also for text and
    // images. A disabled widget answers false unless evenDisabled.
    bool IsItemHovered(bool evenDisabled = false) const;
    bool IsItemFocused() const;         // has the keyboard / controller focus
    // Active: the mouse button is held on it, or it is a text field being edited.
    bool IsItemActive() const;
    bool IsItemActivated() const;       // became active in this frame
    bool IsItemDeactivated() const;     // stopped being active in this frame
    // An edit is finished: it stopped being active after its value changed (a drag was
    // released, a typed field was left), or its value changed in one step (a checkbox, an
    // arrow key on a slider). The moment to save or apply a setting.
    bool IsItemDeactivatedAfterEdit() const;
    bool IsItemDoubleClicked() const;   // true on the second press
    bool IsItemSubmitted() const;       // Enter was pressed in this InputText
    bool IsAnyItemActive() const;
    bool IsWindowFocused() const;       // the window being built has the focus
    // The GUI uses the pointer: it is over a window, a widget, the main menu bar or a popup,
    // or a widget holds the button. A program asks this before it acts on a click itself.
    bool WantsPointer() const;

    // Gives the last widget the focus once, when its popup or window has just opened.
    void SetItemDefaultFocus();
    // Gives the next widget the focus.
    void FocusNextItem();
    // Scrolls the surrounding child or window just enough to show the last widget.
    void ScrollToItem();

    // ---- Tables ----
    //   if (ui.BeginTable("streams", 2, UITable_Borders | UITable_RowBackground)) {
    //       ui.TableColumn("Track"); ui.TableColumn("Codec");
    //       ui.TableHeaderRow();
    //       for (...) { ui.TableNextRow(); ui.TableNextColumn(); ui.Text(...); ... }
    //       ui.EndTable();
    //   }
    // A cell takes any widgets, below each other or with SameLine; the tallest cell sets the
    // row's height. Columns size themselves to their contents and share the table's width
    // (UITable_ScrollX: they keep their own). width <= 0 fills the container.
    // height > 0: that tall, the rows scroll and the header stays in place.
    bool BeginTable(const char* id, int columns, unsigned flags = 0, float width = 0.f, float height = 0.f);
    // Names the next column, before the first row. width > 0: instead of the measured one.
    void TableColumn(const char* label, float width = 0.f, bool sortable = true);
    void TableHeaderRow();
    // Headers that can be clicked. sortColumn (-1: none) and descending are yours; true when a
    // click changed them, which is when you sort your data. A second click on the same header
    // turns the order round.
    bool TableHeaderRow(int& sortColumn, bool& descending);
    void TableNextRow();
    // Makes the whole row one button: right after TableNextRow, before its first column.
    // Widgets in the row still work. IsItemDoubleClicked and a tooltip may follow it.
    bool TableRowSelectable(const char* id, bool selected = false);
    void TableNextColumn();             // after the last column it starts the next row
    void EndTable();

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
    // The same with an X in the title bar that sets open to false. Submit the window only
    // while open is true. Needs a title bar.
    bool BeginWindow(const char* id, const Rect2D& rect, unsigned flags, bool& open);
    // Always pair with EndWindow, including when false (collapsed).
    // Submit body controls only when BeginWindow returns true.
    void EndWindow();
    void SetNextWindowRect(const Rect2D& rect);
    void SetNextWindowMinSize(Vec2 size);
    // 0 to 1, for the panel behind the contents (text and widgets stay solid). Window art is
    // not drawn below 1.
    void SetNextWindowOpacity(float opacity);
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
    // Room from where the next widget goes to the right and bottom edge of the container.
    Vec2 ContentAvailable() const;
    // An empty widget: leaves room, for SameLine or for drawing into LastItemRect.
    void Dummy(Vec2 size);
    // Size of a label's visible text in the context's font (measure == draw).
    Vec2 CalcTextSize(const char* label) const;
    void BeginColumns(int count, const float* widths = nullptr);
    void NextColumn();
    void EndColumns();
    Rect2D LastItemRect() const;
    // Two widgets with the same name in the same place (loop bodies without PushId) share
    // their state and answer for each other. Each such name is logged once; this is how many
    // widgets of the last finished frame had the id of an earlier one.
    size_t DuplicateIds() const;
    // Draws a red frame around them. Off by default.
    void MarkDuplicateIds(bool enabled);
    UIId LastItemId() const;
    struct ListClipper { int begin = 0, end = 0; };
    // Advances to the first visible row. EndList accounts for skipped tail rows.
    ListClipper ClipList(int count, float rowHeight);
    // The same for a table with very many rows, all of one height (0: one line of text):
    // submit only rows begin .. end. Instead of looping over all of them, after the header.
    ListClipper TableClipRows(int count, float rowHeight = 0.f);
    void EndList(int count, float rowHeight);

    // True when this key combination was pressed: "Ctrl+O", "Space", "F5", "Shift+Left", ",".
    // Write the same text beside the menu item, and ask here as well, because a closed menu
    // submits no items:  if (ui.Shortcut("Ctrl+O")) Open();
    // False while a menu or dialog is open, and while a text field has the keyboard (except for
    // Ctrl combinations the field does not use, and F keys). Each press answers one call.
    // A plain arrow, Home, End, Page or Enter key asked for here no longer moves the focus.
    // repeat: also the keyboard's repeats of a held key.
    bool Shortcut(const char* keys, bool repeat = false);

    void OpenPopup(UIId id);
    // Opens it at the pointer instead of below the last widget: for a right click on a large
    // area, a picture for one.
    void OpenPopupAtPointer(UIId id);
    bool BeginPopup(UIId id);
    bool BeginPopupModal(UIId id, const char* title);
    void EndPopup();
    // A right click on the last widget opens it, below that widget.
    bool BeginPopupContextItem(const char* id = "context");
    void CloseCurrentPopup();
    bool IsPopupOpen(UIId id) const;
    size_t PopupCount() const;
    bool BeginMenuBar();
    void EndMenuBar();
    // A menu bar along the top of the canvas, above every window and below popups. Outside
    // any window; pair with EndMainMenuBar. Windows keep their title bars below it.
    bool BeginMainMenuBar();
    void EndMainMenuBar();
    // The canvas without the main menu bar.
    Rect2D WorkArea() const;
    bool BeginMenu(const char* label);
    bool BeginMenu(const char* label, bool enabled);
    void EndMenu();
    bool MenuItem(const char* label, const char* shortcutText = "", bool checked = false);
    bool MenuItem(const char* label, const char* shortcutText, bool checked, bool enabled);
    bool MenuRadioItem(const char* label, const char* shortcutText, bool selected);

private:
    friend struct UIContextImpl;
    struct Entry { std::any value; uint64_t touched = 0; bool persistent = false; };
    std::unordered_map<UIId, Entry> states_;
    uint64_t frame_ = 0;
    std::unique_ptr<UIContextImpl> impl_;
};
