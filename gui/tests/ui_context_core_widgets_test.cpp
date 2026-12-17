// SPDX-License-Identifier: MIT
#define WINFONT_IMPLEMENTATION
#include "joystick.h"   // JOYSTICK_INFO for the platform stubs below
#include "ui_context.h"
#include "ui_text_input.h"
#include "ui_tooltip.h"
#include "ui_shapes.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include "ui_platform.h"
#include "ui_draw_order.h"

ScreenTheme g_screenTheme;
UIDrawList g_uiDrawList;
UIInputState g_uiInput;
UITheme g_uiTheme = MakeDefaultUITheme();
UIFontSet g_uiFonts;
unsigned char key[256]{};
int mouse_b = 0;
int num_joysticks = 0;
JOYSTICK_INFO joy[MAX_JOYSTICKS]{};
int poll_joystick() { return 0; }
long GetMouseWheel() { return 0; }
bool UIAtlas_FindRegion(const std::string&, const std::string&, UIAtlasRegion&) { return false; }
class TestFontBackend : public winfont::IFontBackend
{
public:
    AtlasId CreateAtlas(const uint8_t*, int, int) override { return 1; }
    void DestroyAtlas(AtlasId) override {}
    void BindAtlas(AtlasId) override {}
    void BeginPass(const winfont::Mat4&, AtlasId) override {}
    void DrawGeometry(const winfont::FontVertex*, size_t) override {}
    void EndPass() override {}
    void SetScissor(int, int, int, int) override {}
    void DisableScissor() override {}
};
namespace
{
    int checks = 0;
    int failures = 0;
    void Check(bool result, const char* name)
    {
        ++checks;
        if (!result) ++failures;
        std::printf("%s: %s\n", result ? "PASS" : "FAIL", name);
    }
    bool Near(float a, float b) { return std::abs(a - b) < .01f; }
    struct Fixture
    {
        UIContext ui;
        UIInputState input;
        Fixture() { ui.Bind(input, g_uiTheme, g_uiFonts); }
        void Begin(float dt = .016f)
        {
            ui.Begin(dt);
            ui.BeginWindow("Core", Rect2D(0, 0, 700, 650));
        }
        void End() { ui.EndWindow(); ui.End(); }
        void Reset() { input = UIInputState{}; }
        void At(const Rect2D& rect)
        {
            input.mouse.pos = { static_cast<int>(rect.x + rect.width * .5f),
                                static_cast<int>(rect.y + rect.height * .5f) };
        }
        void Key(UIId id, UINavigationKey key)
        {
            Reset();
            ui.SetFocus(id);
            input.pressedNavigationKeys = { key };
        }
    };
    bool HasText(const UIContext& unused, UIDrawList& draw, const char* text)
    {
        for (const auto& cmd : draw.Commands())
            if (cmd.type == UIDrawCommandType::Text && cmd.text.text == text) return true;
        return false;
    }
    void Trees()
    {
        Fixture f;
        f.Begin();
        Check(!f.ui.TreeNode("Tree"), "tree initially closed");
        const UIId tree = f.ui.LastItemId();
        const Rect2D treeRect = f.ui.LastItemRect();
        Check(f.ui.CollapsingHeader("Header", true), "header honors default open");
        const UIId header = f.ui.LastItemId();
        f.End();
        f.Key(tree, UINavigationKey::Right);
        f.Begin();
        const bool open = f.ui.TreeNode("Tree");
        Check(open && f.ui.FocusedId() == tree, "Right expands tree without moving focus");
        if (open)
        {
            f.ui.Button("Child");
            Check(f.ui.LastItemRect().x > treeRect.x, "tree indents children");
            f.ui.TreePop();
        }
        f.ui.Button("Sibling");
        Check(Near(f.ui.LastItemRect().x, treeRect.x), "TreePop restores indent");
        f.ui.CollapsingHeader("Header", true);
        f.End();
        f.Reset();
        f.Begin();
        Check(f.ui.TreeNode("Tree"), "tree open state persists");
        f.ui.TreePop();
        f.ui.CollapsingHeader("Header", true);
        f.End();
        f.Key(tree, UINavigationKey::Left);
        f.Begin();
        Check(!f.ui.TreeNode("Tree") && f.ui.FocusedId() == tree,
            "Left collapses tree without moving focus");
        f.ui.CollapsingHeader("Header", true);
        f.End();
        f.Key(header, UINavigationKey::Accept);
        f.Begin();
        f.ui.TreeNode("Tree");
        Check(!f.ui.CollapsingHeader("Header", true), "header can collapse after default open");
        f.End();
    }
    void LabelColumnsAndFloatingFill()
    {
        Fixture f;
        float a = .5f, b = .5f;
        f.Begin();
        f.ui.SliderFloat("x", a, 0.f, 1.f);
        const float measuredShort = f.ui.LastItemRect().x;
        f.ui.PushLabelWidth(200.f);
        f.ui.SliderFloat("x", a, 0.f, 1.f);
        const float alignedShort = f.ui.LastItemRect().x;
        f.ui.SliderFloat("a much longer label", b, 0.f, 1.f);
        const float alignedLong = f.ui.LastItemRect().x;
        f.ui.PopLabelWidth();
        f.End();
        Check(Near(alignedShort, alignedLong) && alignedShort > measuredShort,
            "pushed label width lines up fields with different labels");

        // Popups and flagged windows use the floating fill, not the panel fill.
        auto backingFill = [&](UIDrawLayer level) {
            for (const auto& cmd : f.ui.DrawList().Commands())
                if (cmd.type == UIDrawCommandType::Rect && cmd.stackLevel == level &&
                    cmd.rect.layer == UIDrawLayer::PanelBack)
                    return cmd.rect.style.fillColor;
            return Vec4(-1, -1, -1, -1);
        };
        const Vec4 panel = g_uiTheme.panel.colors.normalFill;
        const Vec4 floating = UITheme_FloatingFill(g_uiTheme);
        const UIId popup = f.ui.GetId("Fill popup");
        f.Begin(); f.ui.Button("Fill anchor"); f.ui.OpenPopup(popup); f.End();
        for (int frame = 0; frame < 2; ++frame)  // first frame only measures
        {
            f.Reset();
            f.Begin(); f.ui.Button("Fill anchor");
            if (f.ui.BeginPopup(popup)) { f.ui.Button("Inside"); f.ui.EndPopup(); }
            f.End();
        }
        const Vec4 popupFill = backingFill(UIDrawLayer::Overlay);
        Check(popupFill.w == 1.f && popupFill.x == floating.x && popupFill.x != panel.x,
            "popup backing uses the opaque floating fill");
        f.Reset();
        f.ui.Begin(.016f);
        f.ui.BeginWindow("Floating fill", Rect2D(800, 100, 300, 200), UIWindow_Movable);
        f.ui.EndWindow();
        f.ui.End();
        Check(backingFill(UIDrawLayer::Content).x == floating.x, "movable window backing uses the floating fill");
        UITheme custom = g_uiTheme;
        custom.overlay.floatingFill = Vec4(.1f, .2f, .3f, 1.f);
        Check(UITheme_FloatingFill(custom).y == .2f, "theme floatingFill overrides the derived fill");
    }
    void Multiline()
    {
        Fixture f;
        std::string notes = "first";
        f.Begin();
        f.ui.InputTextMultiline("Notes", notes, Vec2(-1, 120));
        const Rect2D box = f.ui.LastItemRect();
        const bool labelled = HasText(f.ui, f.ui.DrawList(), "Notes");
        f.End();
        Check(labelled && box.height == 120 && box.width > 300 && box.x + box.width <= 700,
            "multiline fills the content width at the requested height, label above");
        f.Reset(); f.At(box); f.input.mouse.leftPressed = f.input.mouse.leftDown = true;
        f.Begin(); f.ui.InputTextMultiline("Notes", notes, Vec2(-1, 120)); f.End();
        f.Reset();
        f.input.textEvents = { { UITextInputEvents::EventType::EditKey, UIEditKey::End },
            { UITextInputEvents::EventType::EditKey, UIEditKey::Enter },
            { UITextInputEvents::EventType::Character, 's' } };
        f.Begin();
        const bool changed = f.ui.InputTextMultiline("Notes", notes, Vec2(-1, 120));
        f.End();
        Check(changed && notes == "first\ns", "multiline Enter inserts a newline into the bound text");
        notes = "replaced";
        f.Reset(); f.Begin(); f.ui.InputTextMultiline("Notes", notes, Vec2(-1, 120)); f.End();
        Check(notes == "replaced", "external change to the bound text is kept");
    }
    void RadioAndImages()
    {
        Fixture f;
        int value = 1;
        f.Begin();
        f.ui.RadioButton("One", value, 1);
        f.ui.RadioButton("Two", value, 2);
        const UIId two = f.ui.LastItemId();
        f.End();
        f.Key(two, UINavigationKey::Accept);
        f.Begin();
        f.ui.RadioButton("One", value, 1);
        Check(f.ui.RadioButton("Two", value, 2) && value == 2, "radio changes exclusive integer value");
        f.End();
        f.Reset();
        f.Begin();
        const UITextureId image = 1;
        f.ui.Image(image, Vec2(80, 40), Vec4(.1f, .2f, .8f, .9f), Vec4(.5f, .6f, .7f, .8f));
        const auto rect = f.ui.LastItemRect();
        const auto& cmd = f.ui.DrawList().Commands().back();
        Check(Near(rect.width, 80) && Near(rect.height, 40) &&
            cmd.type == UIDrawCommandType::SpriteRect && cmd.spriteRect.texture == image &&
            Near(cmd.spriteRect.uv.y, .2f) && Near(cmd.spriteRect.tint.w, .8f),
            "image forwards size texture UV and tint to shared draw command");
        f.ui.ImageButton("Picture", image, Vec2(64, 32));
        const UIId button = f.ui.LastItemId();
        const Rect2D buttonRect = f.ui.LastItemRect();
        f.End();
        f.Reset();
        f.Begin();
        f.ui.ImageButton("Picture", image, Vec2(64, 32));
        const Rect2D stableButtonRect = f.ui.LastItemRect();
        f.End();
        f.Reset();
        f.At(stableButtonRect);
        f.input.mouse.leftPressed = f.input.mouse.leftDown = true;
        f.Begin();
        Check(!f.ui.ImageButton("Picture", image, Vec2(64, 32)), "image button captures press");
        f.End();
        f.Reset();
        f.At(stableButtonRect);
        f.input.mouse.leftReleased = true;
        f.Begin();
        Check(f.ui.ImageButton("Picture", image, Vec2(64, 32)), "image button mouse release activates");
        f.End();
        f.Key(button, UINavigationKey::Accept);
        f.Begin();
        Check(f.ui.ImageButton("Picture", image, Vec2(64, 32)), "image button semantic Accept activates");
        f.End();
    }
    void Lists()
    {
        Fixture f;
        std::vector<int> selection;
        Rect2D rows[6];
        UIId ids[6];
        auto list = [&]
        {
            if (f.ui.BeginListBox("Choices", Vec2(300, 250)))
            {
                for (int i = 0; i < 6; ++i)
                {
                    f.ui.MultiSelect(("Choice " + std::to_string(i)).c_str(), i, selection);
                    rows[i] = f.ui.LastItemRect();
                    ids[i] = f.ui.LastItemId();
                }
                f.ui.EndListBox();
            }
        };
        f.Begin(); list(); f.End();
        auto click = [&](int row, unsigned mods)
        {
            const Rect2D target = rows[row];
            f.Reset(); f.At(target); f.input.keyMods = mods;
            f.input.mouse.leftPressed = f.input.mouse.leftDown = true;
            f.Begin(); list(); f.End();
            f.Reset(); f.At(target); f.input.keyMods = mods;
            f.input.mouse.leftReleased = true;
            f.Begin(); list(); f.End();
        };
        click(1, 0);
        Check(selection == std::vector<int>{1}, "list click selects one");
        click(3, UI_KEYMOD_CTRL);
        Check(selection == std::vector<int>({1, 3}), "Ctrl click adds selection");
        click(1, UI_KEYMOD_CTRL);
        Check(selection == std::vector<int>{3}, "Ctrl click toggles selection off");
        click(4, UI_KEYMOD_SHIFT);
        Check(selection == std::vector<int>({1, 2, 3, 4}), "Shift click selects range from anchor");
        f.Key(ids[4], UINavigationKey::Down);
        f.input.keyMods = UI_KEYMOD_SHIFT;
        f.Begin(); list(); f.End();
        Check(selection == std::vector<int>({1, 2, 3, 4, 5}), "Shift Down extends list range");
        f.Key(ids[5], UINavigationKey::Up);
        f.input.keyMods = UI_KEYMOD_SHIFT;
        f.Begin(); list(); f.End();
        Check(selection == std::vector<int>({1, 2, 3, 4}), "Shift Up shrinks list range");
    }
    void Tabs()
    {
        Fixture f;
        bool first = false, second = false;
        UIId firstId = 0, secondId = 0;
        Rect2D firstRect, secondRect;
        auto tabs = [&]
        {
            if (f.ui.BeginTabBar("Pages"))
            {
                first = f.ui.BeginTabItem("First");
                firstId = f.ui.LastItemId();
                firstRect = f.ui.LastItemRect();
                if (first) { f.ui.Label("First page"); f.ui.EndTabItem(); }
                second = f.ui.BeginTabItem("Second");
                secondId = f.ui.LastItemId();
                secondRect = f.ui.LastItemRect();
                if (second) { f.ui.Label("Second page"); f.ui.EndTabItem(); }
                f.ui.EndTabBar();
            }
        };
        f.Begin(); tabs(); f.End();
        Check(first && !second, "first tab selected by default");
        f.Key(secondId, UINavigationKey::Accept);
        f.Begin(); tabs(); f.End();
        Check(!first && second, "Accept selects focused tab");
        f.Reset();
        f.Begin(); tabs(); f.End();
        Check(!first && second, "tab selection persists");
        f.Key(secondId, UINavigationKey::Left);
        f.Begin(); tabs(); f.End();
        Check(first && !second && f.ui.FocusedId() == firstId, "Left switches tabs");
        Check(Near(firstRect.y, secondRect.y) && secondRect.x > firstRect.x,
            "tab heads share a horizontal strip above content");
        f.Reset(); f.At(secondRect);
        f.input.mouse.leftPressed = f.input.mouse.leftDown = true;
        f.Begin(); tabs(); f.End();
        f.Reset(); f.At(secondRect); f.input.mouse.leftReleased = true;
        f.Begin(); tabs(); f.End();
        Check(!first && second, "mouse tab activation submits only newly selected content");
    }
    void ScrollingMultiSelect()
    {
        const auto& padding = g_uiTheme.button.padding;
        const float height = (std::max)(g_uiTheme.button.height,
            Font_MeasureTextHeightScaled(g_uiFonts.ui, "Ag", 1.f) + padding.top + padding.bottom);
        const float stride = height + g_uiTheme.row.gap;
        for (bool clipped : { true, false })
        {
            Fixture f;
            std::vector<int> selection;
            UIId ids[30]{};
            Rect2D rows[30];
            Rect2D viewport;
            int first = 0, last = 0;
            auto list = [&]
            {
                f.ui.BeginListBox("Scrolling choices", Vec2(300.f, stride * 8));
                for (int i = 0; i < 30; ++i)
                    ids[i] = f.ui.GetId(("Virtual " + std::to_string(i)).c_str());
                const auto range = clipped ? f.ui.ClipList(30, stride) : UIContext::ListClipper{ 0, 30 };
                first = range.begin;
                last = range.end;
                for (int i = range.begin; i < range.end; ++i)
                {
                    f.ui.MultiSelect(("Virtual " + std::to_string(i)).c_str(), i, selection);
                    rows[i] = f.ui.LastItemRect();
                }
                if (clipped) f.ui.EndList(30, stride);
                f.ui.EndListBox();
                viewport = f.ui.LastItemRect();
            };
            f.Begin(); list(); f.End();
            const float viewportTop = rows[0].y;
            const float viewportBottom = viewportTop + stride * 8;
            f.Key(ids[7], UINavigationKey::Accept);
            f.Begin(); list(); f.End();
            f.Key(ids[7], UINavigationKey::Down);
            f.input.keyMods = UI_KEYMOD_SHIFT;
            f.Begin(); list(); f.End();
            Check(selection == std::vector<int>({7, 8}) && f.ui.FocusedId() == ids[8],
                clipped ? "clipped Shift Down reveals next logical row without wrapping" :
                    "unclipped Shift Down extends logical range");
            Check(rows[8].y + height <= viewportBottom + .01f && (!clipped || (first <= 8 && last > 8)),
                clipped ? "clipper submits newly focused row in same frame" :
                    "unclipped keyboard focus scrolls into view");
            for (int i = 9; i <= 19; ++i)
            {
                f.Key(ids[i - 1], UINavigationKey::Down);
                f.input.keyMods = UI_KEYMOD_SHIFT;
                f.Begin(); list(); f.End();
            }
            Check(selection.size() == 13 && selection.front() == 7 && selection.back() == 19 &&
                f.ui.FocusedId() == ids[19] && rows[19].y + height <= viewportBottom + .01f,
                clipped ? "clipped Shift Down crosses multiple viewports" :
                    "unclipped Shift Down crosses multiple viewports");
            f.Key(ids[19], UINavigationKey::Up);
            f.input.keyMods = UI_KEYMOD_SHIFT;
            f.Begin(); list(); f.End();
            Check(selection.size() == 12 && selection.back() == 18 && f.ui.FocusedId() == ids[18],
                clipped ? "clipped Shift Up shrinks range from stable anchor" :
                    "unclipped Shift Up shrinks range from stable anchor");
            for (int i = 17; i >= 2; --i)
            {
                f.Key(ids[i + 1], UINavigationKey::Up);
                f.input.keyMods = UI_KEYMOD_SHIFT;
                f.Begin(); list(); f.End();
            }
            Check(selection == std::vector<int>({2, 3, 4, 5, 6, 7}) &&
                f.ui.FocusedId() == ids[2] && rows[2].y >= viewportTop - .01f && (!clipped || first <= 2),
                clipped ? "clipped Shift Up reveals earlier viewport" :
                    "unclipped Shift Up reveals earlier viewport");
            for (int i = 3; i <= 10; ++i)
            {
                f.Key(ids[i - 1], UINavigationKey::Down);
                f.Begin(); list(); f.End();
            }
            Check(f.ui.FocusedId() == ids[10] && rows[10].y + height <= viewportBottom + .01f &&
                selection == std::vector<int>({2, 3, 4, 5, 6, 7}),
                clipped ? "clipped plain Down reveals focus without changing selection" :
                    "unclipped plain Down reveals focus without changing selection");
        }
        Fixture plain;
        UIId plainIds[3];
        auto simple = [&]
        {
            plain.ui.BeginListBox("Plain choices", Vec2(300, 200));
            for (int i = 0; i < 3; ++i)
            {
                plain.ui.Selectable(("Plain " + std::to_string(i)).c_str());
                plainIds[i] = plain.ui.LastItemId();
            }
            plain.ui.EndListBox();
        };
        plain.Begin(); simple(); plain.End();
        plain.Key(plainIds[0], UINavigationKey::Down);
        plain.Begin(); simple(); plain.End();
        Check(plain.ui.FocusedId() == plainIds[1], "plain Selectable list retains ordinary submission navigation");
    }
    void Combo()
    {
        Fixture f;
        std::vector<std::string> items;
        for (int i = 0; i < 30; ++i) items.push_back("Option " + std::to_string(i));
        int selected = 25;
        f.Begin();
        f.ui.Combo("Choose", selected, items);
        const UIId combo = f.ui.LastItemId();
        const float comboWidth = f.ui.LastItemRect().width;
        f.End();
        f.Key(combo, UINavigationKey::Accept);
        f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        Check(f.ui.PopupCount() == 1, "combo opens on existing popup stack");
        Check(!HasText(f.ui, f.ui.DrawList(), "Option 24"), "combo first frame remains hidden for measuring");
        f.Reset();
        f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        Check(HasText(f.ui, f.ui.DrawList(), "Option 25"), "combo scrolls current item into view");
        bool wideEnough = false;
        for (const auto& cmd : f.ui.DrawList().Commands())
            if (cmd.type == UIDrawCommandType::Rect && cmd.stackLevel == UIDrawLayer::Overlay &&
                cmd.rect.layer == UIDrawLayer::PanelBack) wideEnough = cmd.rect.rect.width >= comboWidth;
        Check(wideEnough, "combo popup is at least as wide as its anchor");
        int submitted = 0;
        for (const auto& cmd : f.ui.DrawList().Commands())
            if (cmd.type == UIDrawCommandType::Text && cmd.text.text.find("Option ") == 0) ++submitted;
        Check(submitted <= 10, "long combo clips submission to about eight rows");
        f.Reset(); f.input.pressedNavigationKeys = { UINavigationKey::Down };
        f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        f.Reset(); f.input.pressedNavigationKeys = { UINavigationKey::Accept };
        f.Begin();
        Check(f.ui.Combo("Choose", selected, items) && selected == 26,
            "combo Down and Accept choose next item");
        f.End();
        Check(f.ui.PopupCount() == 0, "combo selection closes popup");
        f.Key(combo, UINavigationKey::Accept);
        f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        f.Reset(); f.input.pressedNavigationKeys = { UINavigationKey::Cancel };
        f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        Check(f.ui.PopupCount() == 0 && selected == 26, "Cancel closes combo without changing selection");
        f.Key(combo, UINavigationKey::Accept);
        f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        f.Reset(); f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        for (int i = 0; i < 20; ++i)
        {
            f.Reset(); f.input.pressedNavigationKeys = { UINavigationKey::Up };
            f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        }
        Check(HasText(f.ui, f.ui.DrawList(), "Option 6"),
            "combo navigation scrolls focused candidate across clipped boundaries");
        f.Reset(); f.input.pressedNavigationKeys = { UINavigationKey::Accept };
        f.Begin();
        Check(f.ui.Combo("Choose", selected, items) && selected == 6,
            "combo accepts candidate reached beyond initial visible rows");
        f.End();
        f.Key(combo, UINavigationKey::Accept);
        f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        f.Reset(); f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        Rect2D option;
        for (const auto& cmd : f.ui.DrawList().Commands())
            if (cmd.type == UIDrawCommandType::Text && cmd.text.text == "Option 7") option = cmd.text.rect;
        f.Reset(); f.At(option); f.input.mouse.leftPressed = f.input.mouse.leftDown = true;
        f.Begin(); f.ui.Combo("Choose", selected, items); f.End();
        f.Reset(); f.At(option); f.input.mouse.leftReleased = true;
        f.Begin();
        Check(f.ui.Combo("Choose", selected, items) && selected == 7 && f.ui.PopupCount() == 0,
            "Combo helper picks visible row by mouse");
        f.End();

        Fixture custom;
        bool picked = false;
        Rect2D row;
        auto submit = [&]
        {
            if (custom.ui.BeginCombo("Custom", "Preview"))
            {
                if (custom.ui.Selectable("Pick me"))
                {
                    picked = true;
                    custom.ui.CloseCurrentPopup();
                }
                row = custom.ui.LastItemRect();
                custom.ui.EndCombo();
            }
        };
        custom.Begin(); submit(); const UIId customId = custom.ui.LastItemId(); custom.End();
        custom.Key(customId, UINavigationKey::Accept);
        custom.Begin(); submit(); custom.End();
        custom.Reset(); custom.Begin(); submit(); custom.End();
        custom.Reset(); custom.At(row);
        custom.input.mouse.leftPressed = custom.input.mouse.leftDown = true;
        custom.Begin(); submit(); custom.End();
        custom.Reset(); custom.At(row); custom.input.mouse.leftReleased = true;
        custom.Begin(); submit(); custom.End();
        Check(picked && custom.ui.PopupCount() == 0, "BeginCombo content picks through normal mouse interaction");
    }
    void TooltipAndProgress()
    {
        Fixture f;
        f.Begin(); f.ui.Button("Hint target"); const Rect2D target = f.ui.LastItemRect(); f.End();
        auto frame = [&](float dt)
        {
            f.Reset(); f.At(target);
            f.Begin(dt); f.ui.Button("Hint target"); f.ui.SetItemTooltip("Dwell hint"); f.End();
            return HasText(f.ui, f.ui.DrawList(), "Dwell hint");
        };
        Check(!frame(.01f) && !frame(.49f), "item tooltip waits full dwell interval");
        Check(frame(.02f), "item tooltip appears through existing tooltip path");
        bool tooltipStack = false;
        for (const auto& cmd : f.ui.DrawList().Commands())
            if (cmd.type == UIDrawCommandType::Text && cmd.text.text == "Dwell hint")
                tooltipStack = cmd.stackLevel == UIDrawLayer::Tooltip;
        Check(tooltipStack, "item tooltip uses Tooltip stacking scope");
        f.Reset(); f.Begin();
        f.ui.ProgressBar(.5f, Vec2(200, 24), "Half done");
        Check(Near(f.ui.LastItemRect().width, 200) && HasText(f.ui, f.ui.DrawList(), "Half done"),
            "progress bar honors explicit size and overlay");
        const auto& commands = f.ui.DrawList().Commands();
        bool halfFill = false;
        for (const auto& cmd : commands)
            if (cmd.type == UIDrawCommandType::Rect && Near(cmd.rect.rect.width, 100) &&
                Near(cmd.rect.rect.height, 24)) halfFill = true;
        Check(halfFill, "progress bar draws proportional fill");
        f.ui.ProgressBar(2.f, Vec2(200, 24));
        Check(HasText(f.ui, f.ui.DrawList(), "100%"), "progress bar clamps fraction to one");
        f.End();
    }
    void ColumnsWithComboAndTabs()
    {
        Fixture f;
        Rect2D anchor, radio, firstTab, body, sibling;
        UIId comboId = 0, returnedId = 0;
        Rect2D returnedAnchor;
        std::vector<std::string> items{ "First choice", "Second choice" };
        int selected = 0, mode = 0;
        auto columns = [&]
        {
            f.ui.BeginColumns(3);
            f.ui.Label("Left column");
            f.ui.NextColumn();
            comboId = f.ui.GetId("Column combo");
            f.ui.SetNextItemWidth(-1.f);
            f.ui.Combo("Column combo", selected, items);
            returnedId = f.ui.LastItemId();
            returnedAnchor = f.ui.LastItemRect();
            f.ui.RadioButton("Mode A", mode, 0);
            radio = f.ui.LastItemRect();
            f.ui.SameLine();
            f.ui.RadioButton("Mode B", mode, 1);
            f.ui.BeginTabBar("Column tabs");
            if (f.ui.BeginTabItem("Overview"))
            {
                firstTab = f.ui.LastItemRect();
                f.ui.Label("Tab body");
                body = f.ui.LastItemRect();
                f.ui.EndTabItem();
            }
            if (f.ui.BeginTabItem("Options")) f.ui.EndTabItem();
            f.ui.EndTabBar();
            f.ui.Button("After tabs");
            sibling = f.ui.LastItemRect();
            f.ui.NextColumn();
            f.ui.Label("Right column");
            f.ui.EndColumns();
        };
        f.Begin(); columns(); f.End();
        anchor = returnedAnchor;
        Check(Near(body.x, anchor.x) && Near(sibling.x, anchor.x) && Near(firstTab.x, anchor.x),
            "tab body and following sibling stay in active column");
        const float radioY = radio.y;
        f.Key(comboId, UINavigationKey::Accept);
        f.Begin(); columns(); f.End();
        Check(returnedId == comboId && Near(returnedAnchor.x, anchor.x) && Near(returnedAnchor.y, anchor.y) &&
            Near(returnedAnchor.height, anchor.height), "opening combo preserves anchor LastItemRect and ID");
        f.Reset(); f.Begin(); columns(); f.End();
        Check(returnedId == comboId && Near(returnedAnchor.y, anchor.y) && Near(radio.y, radioY) &&
            Near(body.x, anchor.x) && Near(sibling.x, anchor.x),
            "visible combo popup preserves surrounding column flow");
    }

    // A frame of one auto-run script: the widgets come from a callback.
    struct Screen : Fixture
    {
        std::function<void()> body;
        void Frame() { Begin(); body(); End(); }
        void Idle() { Reset(); input.mouse.pos = { -100, -100 }; Frame(); }
        void Press(const Rect2D& r) { Reset(); At(r); input.mouse.leftPressed = input.mouse.leftDown = true; Frame(); }
        void Hold(int x, int y) { Reset(); input.mouse.pos = { x, y }; input.mouse.leftDown = true; Frame(); }
        void Release(const Rect2D& r) { Reset(); At(r); input.mouse.leftReleased = true; Frame(); }
        void Nav(UINavigationKey key) { Reset(); input.mouse.pos = { -100, -100 }; input.pressedNavigationKeys = { key }; Frame(); }
        const UIDrawTextCommand* Find(const char* text)
        {
            for (const auto& cmd : ui.DrawList().Commands())
                if (cmd.type == UIDrawCommandType::Text && cmd.text.text == text) return &cmd.text;
            return nullptr;
        }
    };
    bool Same(const Vec4& a, const Vec4& b) { return Near(a.x, b.x) && Near(a.y, b.y) && Near(a.z, b.z) && Near(a.w, b.w); }

    void DisabledWidgets()
    {
        Screen f;
        bool off = true, flag = false, tip = false;
        int clicks = 0;
        float value = .5f;
        std::string text = "abc";
        Rect2D button, check, after;
        UIId afterId = 0;
        bool hovered = false, hoveredDisabled = false;
        f.body = [&] {
            f.ui.Button("First");
            f.ui.BeginDisabled(off);
            if (f.ui.Button("Play")) ++clicks;
            button = f.ui.LastItemRect();
            hovered = f.ui.IsItemHovered();
            hoveredDisabled = f.ui.IsItemHovered(true);
            f.ui.BeginDisabled(false);          // nesting never enables
            f.ui.Checkbox("Check", flag);
            check = f.ui.LastItemRect();
            f.ui.EndDisabled();
            f.ui.SliderFloat("Slide", value, 0.f, 1.f);
            f.ui.InputText("Edit", text);
            f.ui.EndDisabled();
            f.ui.Button("After");
            after = f.ui.LastItemRect();
            afterId = f.ui.LastItemId();
        };
        (void)tip;
        f.Idle();
        f.Press(button); f.Release(button); f.Press(check); f.Release(check);
        Check(clicks == 0 && !flag, "disabled widgets ignore clicks, also in a nested BeginDisabled(false)");
        f.Press(button);
        Check(!hovered && hoveredDisabled, "a disabled widget is hovered only when asked for evenDisabled");
        const auto* label = f.Find("Play");
        Check(label && Same(label->style.color, g_uiTheme.button.colors.disabledText), "a disabled button has the disabled text colour");
        f.Idle();
        f.Nav(UINavigationKey::Next); f.Nav(UINavigationKey::Next);
        Check(f.ui.FocusedId() == afterId, "keyboard navigation steps over disabled widgets");
        off = false;
        f.Idle(); f.Press(button); f.Release(button); f.Press(check); f.Release(check);
        Check(clicks == 1 && flag, "the same widgets work when the scope is not disabled");
        f.Press(button);
        off = true;
        f.Idle();
        Check(f.ui.FocusedId() == 0 && f.ui.ActiveId() == 0, "a widget that becomes disabled loses focus and press");
    }

    void PlainText()
    {
        Screen f;
        Rect2D wrapped, single;
        const std::string lorem = "The quick brown fox jumps over the lazy dog and runs away from it";
        f.body = [&] {
            f.ui.Text("C:/a##b.mp4");
            f.ui.TextDisabled("grey");
            f.ui.TextColored(Vec4(1.f, .25f, 0.f, 1.f), "red");
            f.ui.Text("one\ntwo");
            f.ui.TextWrapped("short");
            single = f.ui.LastItemRect();
            f.ui.TextWrapped(lorem.c_str(), 160.f);
            wrapped = f.ui.LastItemRect();
            f.ui.TextWrapped("a/very/long/path/without/any/space/in/it/that/does/not/fit.mp4", 90.f);
            f.ui.SeparatorText("Tracks##x");
        };
        f.Idle();
        Check(f.Find("C:/a##b.mp4") != nullptr, "Text draws ## as it is");
        Check(f.Find("grey") && Same(f.Find("grey")->style.color, g_uiTheme.disabledText), "TextDisabled uses the disabled text colour");
        Check(f.Find("red") && Same(f.Find("red")->style.color, Vec4(1.f, .25f, 0.f, 1.f)), "TextColored uses the colour given");
        Check(f.Find("one") && f.Find("two") && f.Find("two")->rect.y > f.Find("one")->rect.y, "a newline starts a new line");
        Check(f.Find("Tracks") != nullptr, "SeparatorText shows its visible label");
        std::string joined;
        int lines = 0;
        bool fits = true;
        for (const auto& cmd : f.ui.DrawList().Commands())
            if (cmd.type == UIDrawCommandType::Text && cmd.text.rect.y >= wrapped.y - .5f &&
                cmd.text.rect.y < wrapped.y + wrapped.height - .5f)
            {
                joined += (lines++ ? " " : "") + cmd.text.text;
                fits = fits && f.ui.CalcTextSize(cmd.text.text.c_str()).x <= 160.5f;
            }
        Check(joined == lorem && lines >= 3 && fits, "TextWrapped breaks at spaces, loses no word and fits the width");
        Check(wrapped.height > single.height, "wrapped text reserves the height of its lines");
        std::string path;
        for (const auto& cmd : f.ui.DrawList().Commands())
            if (cmd.type == UIDrawCommandType::Text && cmd.text.rect.y > wrapped.y + wrapped.height && cmd.text.text != "Tracks")
                path += cmd.text.text;
        Check(path == "a/very/long/path/without/any/space/in/it/that/does/not/fit.mp4", "a word longer than the line is cut, not lost");
    }

    void ItemState()
    {
        Screen f;
        float value = .2f;
        bool flag = false;
        std::string text;
        bool activated = false, deactivated = false, finished = false, active = false;
        Rect2D slider, check, field, other;
        int which = 0, textDone = 0, checkDone = 0, submitted = 0;
        bool doubled = false, anyActive = false;
        f.body = [&] {
            anyActive = f.ui.IsAnyItemActive();
            f.ui.SliderFloat("##s", value, 0.f, 1.f, "");
            slider = f.ui.LastItemRect();
            activated = f.ui.IsItemActivated(); deactivated = f.ui.IsItemDeactivated();
            finished = f.ui.IsItemDeactivatedAfterEdit(); active = f.ui.IsItemActive();
            f.ui.Checkbox("Flag", flag);
            check = f.ui.LastItemRect();
            checkDone += f.ui.IsItemDeactivatedAfterEdit();
            f.ui.InputTextWithHint("##t", "Blank: default", text);
            field = f.ui.LastItemRect();
            textDone += f.ui.IsItemDeactivatedAfterEdit();
            submitted += f.ui.IsItemSubmitted();
            f.ui.Button("Other");
            other = f.ui.LastItemRect();
            doubled = f.ui.IsItemDoubleClicked();
        };
        (void)which;
        f.Idle();
        Check(!activated && !deactivated && !active && !anyActive, "an untouched widget is not active");
        f.Press(slider);
        Check(activated && active && !deactivated && !finished, "pressing a slider activates it");
        f.Hold((int)(slider.x + slider.width * .9f), (int)(slider.y + 4));
        Check(!activated && active && !finished && value > .7f && anyActive, "a held slider stays active without a second activation");
        f.Release(Rect2D(500, 500, 10, 10));
        Check(deactivated && finished && !active, "releasing a dragged slider, also outside it, finishes the edit");
        f.Idle();
        Check(!deactivated && !finished, "the end of an edit is reported once");
        f.Press(slider); f.Release(slider);
        const float settled = value;
        f.Press(slider); f.Release(slider);
        Check(value == settled && deactivated && !finished, "a press that changes nothing is no edit");
        f.Press(check); f.Release(check);
        Check(flag && checkDone == 1, "a checkbox finishes its edit in the click");

        Check(f.Find("Blank: default") && Same(f.Find("Blank: default")->style.color, g_uiTheme.disabledText), "an empty field shows its hint in grey");
        f.Press(field); f.Release(field);
        f.Reset(); f.input.textEvents.push_back({ UITextInputEvents::EventType::Character, 'e', 0 }); f.Frame();
        Check(text == "e" && !f.Find("Blank: default") && textDone == 0, "typing replaces the hint and is not finished yet");
        f.Reset(); f.input.textEvents.push_back({ UITextInputEvents::EventType::EditKey, UIEditKey::Enter, 0 }); f.Frame();
        Check(submitted == 1, "Enter in a field is reported by IsItemSubmitted");
        f.Press(other); f.Release(other);
        Check(textDone == 1, "leaving a changed field, for a widget submitted after it, finishes the edit");
        f.Idle();
        Check(textDone == 1 && submitted == 1, "field events are reported once");
        f.Reset(); f.At(other); f.input.mouse.leftPressed = f.input.mouse.leftDown = f.input.mouse.leftDoubleClicked = true; f.Frame();
        Check(doubled, "a double click on the last widget is seen");
    }

    void NumbersWithLimits()
    {
        Screen f;
        int delay = 9990;
        Rect2D drag;
        f.body = [&] {
            f.ui.DragInt("##d", delay, 1.f, -10000, 10000, "%+d ms");
            drag = f.ui.LastItemRect();
        };
        f.Idle();
        Check(f.Find("+9990 ms") != nullptr, "a number is shown in the caller's format");
        f.Press(drag);
        f.Hold((int)(drag.x + drag.width * .5f) + 400, (int)drag.y + 4);
        Check(delay == 10000, "a drag stops at its maximum");
    }

    void FocusAndScroll()
    {
        Screen f;
        int target = -1;
        bool focusNext = false;
        UIId second = 0, popup = 0, close = 0;
        Rect2D list, row;
        f.body = [&] {
            f.ui.Button("One");
            if (focusNext) f.ui.FocusNextItem();
            f.ui.Button("Two");
            second = f.ui.LastItemId();
            f.ui.BeginChild("list", Vec2(200, 100));
            for (int i = 0; i < 40; ++i)
            {
                f.ui.PushId(i);
                f.ui.SelectableText("##row", "x##y");
                if (i == target) { f.ui.ScrollToItem(); row = f.ui.LastItemRect(); }
                f.ui.PopId();
            }
            f.ui.EndChild();
            list = f.ui.LastItemRect();
            popup = f.ui.GetId("ask");
            if (f.ui.BeginPopupModal(popup, "Ask"))
            {
                f.ui.Button("Retry");
                f.ui.Button("Close");
                close = f.ui.LastItemId();
                f.ui.SetItemDefaultFocus();
                f.ui.EndPopup();
            }
        };
        f.Idle();
        Check(f.Find("x##y") != nullptr, "SelectableText shows ## as it is");
        focusNext = true; f.Idle(); focusNext = false;
        Check(f.ui.FocusedId() == second, "FocusNextItem focuses the widget after it");
        target = 30; f.Idle(); f.Idle(); f.Idle();
        Check(row.y >= 0 && row.y + row.height <= 650 && row.y < 300, "ScrollToItem brings a far row into view");
        target = -1;
        f.ui.OpenPopup(popup); f.Idle(); f.Idle();
        Check(f.ui.FocusedId() == close, "SetItemDefaultFocus focuses its widget when the popup opens");
        f.Nav(UINavigationKey::Previous);
        const UIId moved = f.ui.FocusedId();
        f.Idle();
        Check(moved != close && f.ui.FocusedId() == moved, "the default focus is given once and can be left");
    }

    void Tables()
    {
        Screen f;
        unsigned flags = UITable_Borders | UITable_RowBackground | UITable_Resizable;
        int clicks = 0;
        std::vector<Rect2D> cells;
        Rect2D after, table;
        f.body = [&] {
            cells.clear();
            if (f.ui.BeginTable("t", 3, flags, 420.f))
            {
                f.ui.TableColumn("Id"); f.ui.TableColumn("Codec / format"); f.ui.TableColumn("Title");
                f.ui.TableHeaderRow();
                for (int r = 0; r < 3; ++r)
                {
                    f.ui.PushId(r);
                    f.ui.TableNextRow();
                    f.ui.TableNextColumn(); f.ui.Text("7"); cells.push_back(f.ui.LastItemRect());
                    f.ui.TableNextColumn(); f.ui.Text("truehd"); cells.push_back(f.ui.LastItemRect());
                    if (r == 1) f.ui.Text("second line");
                    f.ui.TableNextColumn();
                    if (f.ui.Button("Pick")) ++clicks;
                    cells.push_back(f.ui.LastItemRect());
                    f.ui.PopId();
                }
                f.ui.EndTable();
            }
            table = f.ui.LastItemRect();
            f.ui.Button("After");
            after = f.ui.LastItemRect();
        };
        f.Idle(); f.Idle();
        Check(f.Find("Codec / format") && Near(f.Find("Codec / format")->rect.x, cells[1].x), "a header stands over its column");
        Check(Near(cells[1].x, cells[4].x) && Near(cells[4].x, cells[7].x) && cells[0].x < cells[1].x && cells[1].x < cells[2].x, "cells line up in columns");
        Check(cells[1].x - cells[0].x < cells[2].x - cells[1].x, "a column with little in it is narrower");
        Check(cells[6].y - cells[3].y > cells[3].y - cells[0].y, "the tallest cell sets the height of its row");
        Check(Near(table.width, 420.f) && after.y >= table.y + table.height && Near(after.x, table.x), "the layout goes on below the table");
        f.Press(cells[5]); f.Release(cells[5]);
        Check(clicks == 1, "a button in a cell can be clicked");

        const float edge = cells[1].x - 6.f;
        f.Press(Rect2D(edge - 2.f, table.y + 4.f, 4.f, 4.f));
        f.Hold((int)edge + 60, (int)table.y + 6);
        f.Release(Rect2D(edge + 58.f, table.y + 4.f, 4.f, 4.f));
        f.Idle();
        Check(std::abs(cells[1].x - 6.f - (edge + 60.f)) < 2.5f && Near(table.width, 420.f), "dragging a column edge moves it, the table keeps its width");
        f.Press(cells[8]); f.Release(cells[8]);
        Check(clicks == 2, "cells still take clicks after a resize");

        flags = UITable_ScrollX;
        Screen g;
        Rect2D first, all;
        g.body = [&] {
            g.ui.BeginTable("wide", 2, flags, 200.f);
            g.ui.TableColumn("A", 180.f); g.ui.TableColumn("B", 180.f);
            g.ui.TableNextRow();
            g.ui.TableNextColumn(); g.ui.Text("left"); first = g.ui.LastItemRect();
            g.ui.TableNextColumn(); g.ui.Text("right");
            g.ui.EndTable();
            all = g.ui.LastItemRect();
        };
        g.Idle(); g.Idle();
        const float before = first.x;
        g.Press(Rect2D(all.x + all.width - 6.f, all.y + all.height - 6.f, 4.f, 4.f));
        g.Hold((int)(all.x + all.width) + 200, (int)(all.y + all.height) - 4);
        g.Idle();
        Check(Near(before - first.x, 160.f), "a table wider than its place scrolls sideways to its end");
    }

    void MainMenuAndClose()
    {
        UIContext ui;
        UIInputState input;
        ui.Bind(input, g_uiTheme, g_uiFonts);
        ui.SetCanvasSize(Vec2(800, 600));
        Rect2D file, view, window;
        bool fileOpen = false, viewOpen = false, open = true, wants = false, quit = false, infoChosen = false;
        const auto frame = [&](int x, int y, bool press = false, bool release = false) {
            input = UIInputState{};
            input.mouse.pos = { x, y };
            input.mouse.leftPressed = press; input.mouse.leftDown = press; input.mouse.leftReleased = release;
            input.mouse.anyPressed = press;
            ui.Begin(.016f);
            wants = ui.WantsPointer();
            fileOpen = viewOpen = false;
            if (ui.BeginMainMenuBar())
            {
                if (ui.BeginMenu("File"))
                {
                    fileOpen = true;
                    if (ui.MenuItem("Information", "", false, false)) infoChosen = true;
                    if (ui.MenuItem("Quit")) quit = true;
                    ui.EndMenu();
                }
                file = ui.IsPopupOpen(0) ? file : file;
                if (ui.BeginMenu("View")) { viewOpen = true; ui.MenuItem("Full screen"); ui.EndMenu(); }
                ui.BeginMenu("Never", false);
                ui.EndMainMenuBar();
            }
            if (open)
            {
                ui.BeginWindow("Panel", Rect2D(0, 0, 300, 200), UIWindow_Movable | UIWindow_NoSavedLayout, open);
                window = ui.CurrentWindowRect();
                ui.EndWindow();
            }
            ui.End();
        };
        const auto find = [&](const char* text) {
            for (const auto& cmd : ui.DrawList().Commands())
                if (cmd.type == UIDrawCommandType::Text && cmd.text.text == text) return cmd.text.rect;
            return Rect2D();
        };
        const auto mid = [](const Rect2D& r) { return UIPoint{ (int)(r.x + r.width * .5f), (int)(r.y + r.height * .5f) }; };
        frame(700, 500); frame(700, 500);
        file = find("File"); view = find("View");
        Check(file.width > 0 && Near(file.y, view.y) && view.x > file.x, "the main menu bar is one row along the top");
        const Rect2D work = ui.WorkArea();
        Check(work.y > 0 && Near(work.y + work.height, 600.f) && window.y >= work.y, "windows and the work area start below the bar");
        Check(!wants, "the pointer over nothing is left to the program");
        auto p = mid(file); frame(p.x, p.y);
        Check(wants, "the pointer over the bar belongs to the GUI");
        frame(p.x, p.y, true); frame(p.x, p.y, false, true); frame(p.x, p.y); frame(p.x, p.y);
        Check(fileOpen && !viewOpen, "a click opens a menu of the bar");
        p = mid(view); frame(p.x, p.y); frame(p.x, p.y); frame(p.x, p.y);
        Check(viewOpen && !fileOpen, "moving to another title switches menus");
        p = mid(file); frame(p.x, p.y); frame(p.x, p.y); frame(p.x, p.y);
        p = mid(find("Information")); frame(p.x, p.y, true); frame(p.x, p.y, false, true);
        Check(!infoChosen && fileOpen, "a disabled menu item does nothing and leaves the menu open");
        p = mid(find("Quit")); frame(p.x, p.y, true); frame(p.x, p.y, false, true);
        Check(quit, "an enabled menu item is chosen");
        frame(700, 500); frame(700, 500);
        const int x = (int)(window.x + window.width) - 17, y = (int)window.y + 17;
        frame(x, y); frame(x, y, true); Check(open, "the X waits for the release"); frame(x, y, false, true);
        Check(!open, "the X in the title bar closes the window");
        frame(700, 500);
    }

    void RoundTwo()
    {
        // ---- duplicate names ----
        {
            Screen f;
            bool same = true;
            int clicks = 0;
            f.body = [&] {
                for (int i = 0; i < 3; ++i)
                {
                    if (!same) f.ui.PushId(i);
                    clicks += f.ui.Button("Delete");
                    if (!same) f.ui.PopId();
                }
            };
            f.Idle(); f.Idle();
            Check(f.ui.DuplicateIds() == 2, "widgets with the same name in one place are counted");
            same = false; f.Idle(); f.Idle();
            Check(f.ui.DuplicateIds() == 0, "PushId around them makes them different");
        }
        // ---- shortened text ----
        {
            Screen f;
            const std::string name = "A very long film title that does not fit (2026).mkv";
            bool cut = false, fits = true;
            float room = 160.f;
            f.body = [&] {
                cut = f.ui.TextShortened(name.c_str(), room);
                fits = f.ui.TextShortened("short", room);
                f.ui.SetNextItemWidth(150.f);
                f.ui.SelectableText("##row", name.c_str());
            };
            f.Idle();
            const std::string end = f.ui.ShortenText(name.c_str(), room), start = f.ui.ShortenText(name.c_str(), room, UIContext::Shorten::Start);
            Check(cut && !fits && f.Find(end.c_str()), "a text too long for its place is shortened, a short one is not");
            Check(end.size() > 8 && end.substr(end.size() - 3) == "..." && name.compare(0, end.size() - 3, end, 0, end.size() - 3) == 0 &&
                f.ui.CalcTextSize(end.c_str()).x <= room, "the end is replaced by dots and the rest fits");
            Check(start.substr(0, 3) == "..." && start.substr(start.size() - 4) == ".mkv" && f.ui.CalcTextSize(start.c_str()).x <= room,
                "a path can lose its start instead");
            Check(f.ui.ShortenText("\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9", 30.f).find("\xC3.") == std::string::npos,
                "a character is never cut in half");
            bool row = false;
            for (const auto& cmd : f.ui.DrawList().Commands())
                row = row || (cmd.type == UIDrawCommandType::Text && cmd.text.text.size() < name.size() - 4 && cmd.text.text != end &&
                    cmd.text.text.compare(0, 6, "A very") == 0);
            Check(row, "a row too narrow for its text shows it shortened");
        }
        // ---- a right-click menu opens below its widget, or at the pointer when asked ----
        for (const bool atPointer : { false, true })
        {
            Screen f;
            Rect2D wide;
            f.body = [&] {
                f.ui.SetNextItemWidth(600.f);
                f.ui.Selectable("Row");
                wide = f.ui.LastItemRect();
                if (atPointer && f.ui.IsItemHovered() && f.input.mouse.rightPressed) f.ui.OpenPopupAtPointer(f.ui.GetId("context"));
                if (f.ui.BeginPopupContextItem()) { f.ui.MenuItem("Remove"); f.ui.EndPopup(); }
            };
            f.Idle();
            f.Reset(); f.input.mouse.pos = { 400, (int)wide.y + 5 }; f.input.mouse.rightPressed = f.input.mouse.anyPressed = true; f.Frame();
            f.Reset(); f.input.mouse.pos = { 400, (int)wide.y + 5 }; f.Frame(); f.Frame();
            const auto* item = f.Find("Remove");
            if (atPointer) Check(item && item->rect.x >= 400.f && item->rect.x < 440.f && item->rect.y < wide.y + 40.f, "OpenPopupAtPointer opens a menu at the pointer");
            else Check(item && item->rect.x < 60.f && item->rect.y >= wide.y + wide.height, "a right-click menu opens below its widget");
        }
        // ---- the focus stays in view ----
        {
            Screen f;
            Rect2D list, focused;
            bool clipped = false;
            f.body = [&] {
                list = Rect2D(0, 0, 0, 0);
                f.ui.BeginChild("list", Vec2(300, 120));
                const auto row = [&](int i) {
                    f.ui.PushId(i);
                    f.ui.Selectable("Row");
                    if (f.ui.IsItemFocused()) focused = f.ui.LastItemRect();
                    f.ui.PopId();
                };
                if (clipped)
                {
                    const float stride = 40.f;
                    const auto rows = f.ui.ClipList(100, stride);
                    for (int i = rows.begin; i < rows.end; ++i) row(i);
                    f.ui.EndList(100, stride);
                }
                else for (int i = 0; i < 30; ++i) row(i);
                f.ui.EndChild();
            };
            f.Idle();
            for (int i = 0; i < 20; ++i) f.Nav(UINavigationKey::Down);
            f.Idle(); f.Idle();
            const float top = g_uiTheme.panel.titleHeight;
            Check(focused.y >= 0.f && focused.y + focused.height <= top + 200.f, "a list scrolls to the row the keyboard moved to");
            clipped = true;
            Screen g;
            g.body = f.body;
            int at = -1;
            g.body = [&] {
                g.ui.BeginChild("long", Vec2(300, 120));
                const auto rows = g.ui.ClipList(100, 40.f);
                for (int i = rows.begin; i < rows.end; ++i)
                {
                    g.ui.PushId(i);
                    g.ui.SetNextItemRect(Rect2D(20, g.ui.CurrentScrollY() * 0.f + 60.f + i * 40.f - g.ui.CurrentScrollY(), 200, 36));
                    g.ui.Selectable("Row");
                    if (g.ui.IsItemFocused()) at = i;
                    g.ui.PopId();
                }
                g.ui.EndList(100, 40.f);
                g.ui.EndChild();
            };
            g.Idle();
            for (int i = 0; i < 12; ++i) g.Nav(UINavigationKey::Down);
            Check(at >= 10, "the keyboard can walk past the visible rows of a clipped list");
        }
        // ---- smooth shapes ----
        {
            struct V { float x, y, r, g, b, a; };
            const auto coverage = [](const std::vector<V>& v, float px, float py) {   // at one point, summed over triangles
                float best = 0.f;
                for (size_t i = 0; i + 2 < v.size(); i += 3)
                {
                    const V &a = v[i], &b = v[i + 1], &c = v[i + 2];
                    const float d = (b.y - c.y) * (a.x - c.x) + (c.x - b.x) * (a.y - c.y);
                    if (std::abs(d) < 1e-7f) continue;
                    const float u = ((b.y - c.y) * (px - c.x) + (c.x - b.x) * (py - c.y)) / d;
                    const float w = ((c.y - a.y) * (px - c.x) + (a.x - c.x) * (py - c.y)) / d;
                    if (u >= -1e-4f && w >= -1e-4f && u + w <= 1.0001f) best = (std::max)(best, u * a.a + w * b.a + (1 - u - w) * c.a);
                }
                return best;
            };
            const Vec4 white(1, 1, 1, 1);
            std::vector<V> v;
            UIShapes::RoundRect(v, Rect2D(10, 10, 40, 20), white, white, 6.f, 1.f);
            Check(coverage(v, 30, 20) > .999f && coverage(v, 30, 10.5f) > .999f && coverage(v, 30, 9.5f) < .001f,
                "a straight edge on a pixel border stays sharp");
            const float corner = coverage(v, 11.5f, 11.5f);
            Check(corner > .05f && corner < .95f, "a pixel on the curve is partly covered");
            v.clear();
            UIShapes::RoundRectBorder(v, Rect2D(10, 10, 40, 20), white, 1.f, 6.f, 1.f);
            Check(coverage(v, 30, 10.5f) > .99f && coverage(v, 30, 11.5f) < .01f && coverage(v, 30, 20) < .001f, "a one pixel round border is one pixel wide");
            v.clear();
            UIShapes::Circle(v, Vec2(20, 20), 8.f, white, 0, 1.f);
            Check(coverage(v, 20, 20) > .999f && coverage(v, 20, 12.f) > .4f && coverage(v, 20, 12.f) < .6f, "half a pixel of a circle's edge is half covered");
            v.clear();
            UIShapes::Line(v, Vec2(0, 0), Vec2(30, 20), white, 2.f, 1.f);
            Check(coverage(v, 15, 10) > .999f && !v.empty() && UIShapes::IsSlanted(Vec2(0, 0), Vec2(3, 2)) && !UIShapes::IsSlanted(Vec2(0, 0), Vec2(3, 0)), "a slanted line is covered in its middle");
            bool whole = true;
            for (int i = 0; i < 20; ++i)   // a one unit line at 75% and 150%
                for (const float scale : { .75f, 1.5f })
                {
                    const Rect2D r = UIShapes::SnapThinRect(Rect2D((float)i, 5.f, 1.f, 50.f), 1.f / scale);
                    const float left = r.x * scale, width = r.width * scale;
                    whole = whole && std::abs(left - std::round(left)) < .01f && std::abs(width - (scale < 1.f ? 1.f : 2.f)) < .01f && Near(r.height, 50.f);
                }
            Check(whole, "a thin line has the same whole number of pixels wherever it is");
        }
    }

    void FieldKinds()
    {
        Screen f;
        std::string fixed = "read me", secret = "p\xC3\xA4ss", number = "12";
        Rect2D a, b, c;
        f.body = [&] {
            f.ui.InputText("##a", fixed, UIField_ReadOnly); a = f.ui.LastItemRect();
            f.ui.InputText("##b", secret, UIField_Password); b = f.ui.LastItemRect();
            f.ui.InputText("##c", number, UIField_Integer, "Number"); c = f.ui.LastItemRect();
        };
        const auto key = [&](uint32_t vk, uint32_t mods = 0) {
            f.Reset(); f.input.mouse.pos = { -100, -100 };
            f.input.textEvents.push_back({ UITextInputEvents::EventType::EditKey, vk, mods }); f.Frame();
        };
        const auto type = [&](uint32_t cp) {
            f.Reset(); f.input.mouse.pos = { -100, -100 };
            f.input.textEvents.push_back({ UITextInputEvents::EventType::Character, cp, 0 }); f.Frame();
        };
        f.Idle();
        f.Press(a); f.Release(a);
        type('x'); key(UIEditKey::Backspace); key('A', UI_KEYMOD_CTRL); key('X', UI_KEYMOD_CTRL); key('V', UI_KEYMOD_CTRL);
        std::string clip;
        Check(fixed == "read me" && UIPlatform_Get()->GetClipboardText(clip) && clip == "read me", "a read-only field can be copied, not changed");
        f.Press(b); f.Release(b);
        Check(f.Find("****") && !f.Find(secret.c_str()), "a password shows one dot for each character");
        key(UIEditKey::End); type('!'); key(UIEditKey::Left); key(UIEditKey::Backspace);
        Check(secret == "p\xC3\xA4s!", "a password is edited like any text");
        key('A', UI_KEYMOD_CTRL); key('C', UI_KEYMOD_CTRL);
        Check(UIPlatform_Get()->GetClipboardText(clip) && clip == "read me", "a password cannot be copied");
        f.Press(c); f.Release(c); key(UIEditKey::End);
        type('a'); type('3'); type('.');
        Check(number == "123", "a number field takes digits only");
        UIPlatform_Get()->SetClipboardText("x4y5"); key('V', UI_KEYMOD_CTRL);
        Check(number == "12345", "also when pasting");
    }

    void RepeatAndWindows()
    {
        Screen f;
        int count = 0;
        Rect2D r;
        f.body = [&] { count += f.ui.RepeatButton("+"); r = f.ui.LastItemRect(); };
        f.Idle();
        f.Press(r);
        Check(count == 1, "a repeat button answers at the press");
        for (int i = 0; i < 60; ++i) f.Hold((int)r.x + 4, (int)r.y + 4);   // about a second
        Check(count >= 6 && count <= 11, "and again and again while it is held");
        const int before = count;
        f.Release(r);
        Check(count == before, "the release is not one more");
        f.Nav(UINavigationKey::Accept);
        Check(count == before + 1, "the keyboard presses it once");

        UIContext ui;
        UIInputState input;
        ui.Bind(input, g_uiTheme, g_uiFonts);
        ui.SetCanvasSize(Vec2(800, 600));
        unsigned top = UIWindow_NoInput;
        int clicks = 0;
        Rect2D button;
        float alpha = -1.f;
        const auto frame = [&](bool press, bool release) {
            input = UIInputState{};
            input.mouse.pos = { (int)(button.x + 5), (int)(button.y + 5) };
            input.mouse.leftPressed = input.mouse.leftDown = press; input.mouse.leftReleased = release;
            ui.Begin(.016f);
            ui.SetNextWindowOpacity(.25f);
            ui.BeginWindow("Notice", Rect2D(0, 0, 400, 300), top | UIWindow_OnTop | UIWindow_NoSavedLayout);
            ui.Button("Covering");
            ui.EndWindow();
            ui.BeginWindow("Below", Rect2D(0, 0, 400, 300), UIWindow_NoSavedLayout | UIWindow_Movable);
            if (ui.Button("Click me")) ++clicks;
            button = ui.LastItemRect();
            ui.EndWindow();
            ui.End();
        };
        frame(false, false); frame(false, false); frame(true, false); frame(false, true);
        Check(clicks == 1, "clicks go through a window without input");
        UIDrawOrder order;
        order.Build(ui.DrawList());
        std::string last;
        for (size_t i = 0; i < order.Size(); ++i)
        {
            const auto& cmd = order.At(ui.DrawList(), i);
            if (cmd.type == UIDrawCommandType::Text) last = cmd.text.text;
        }
        for (const auto& cmd : ui.DrawList().Commands())
            if (alpha < 0.f && cmd.type == UIDrawCommandType::Rect && Near(cmd.rect.rect.width, 400.f)) alpha = cmd.rect.style.fillColor.w;
        Check(last == "Covering", "a window that stays on top is drawn last, also after a click below it");
        Check(Near(alpha, UITheme_FloatingFill(g_uiTheme).w * .25f), "SetNextWindowOpacity makes the panel see-through");
        top = 0;
        frame(false, false); frame(false, false); frame(true, false); frame(false, true);
        Check(clicks == 1, "without that flag the window on top takes the click");
    }

    void Shortcuts()
    {
        Screen f;
        int open = 0, play = 0, seek = 0, step = 0;
        std::string text;
        Rect2D field;
        UIId first = 0, popup = 0;
        bool arrows = true;
        f.body = [&] {
            f.ui.Button("First"); first = f.ui.LastItemId();
            f.ui.Button("Second");
            f.ui.InputText("##t", text); field = f.ui.LastItemRect();
            open += f.ui.Shortcut("Ctrl+O");
            play += f.ui.Shortcut("Space");
            step += f.ui.Shortcut(",");
            if (arrows) seek += f.ui.Shortcut("Down", true);
            popup = f.ui.GetId("p");
            if (f.ui.BeginPopup(popup)) { f.ui.Button("In popup"); f.ui.EndPopup(); }
        };
        const auto key = [&](uint32_t vk, uint32_t mods = 0, bool repeat = false, bool navDown = false) {
            f.Reset(); f.input.mouse.pos = { -100, -100 };
            f.input.keyPresses.push_back({ vk, mods, repeat });
            if (navDown) f.input.pressedNavigationKeys = { UINavigationKey::Down };
            f.Frame();
        };
        f.Idle();
        key('O', UI_KEYMOD_CTRL); key('O'); key('O', UI_KEYMOD_CTRL | UI_KEYMOD_SHIFT);
        Check(open == 1, "a shortcut answers to exactly its keys");
        key(0x20); key(0x20, 0, true); key(0xBC);
        Check(play == 1 && step == 1, "a held key counts once, names and signs are understood");
        key(UIEditKey::Down); key(UIEditKey::Down, 0, true);
        Check(seek == 2, "unless repeats are asked for");
        f.ui.SetFocus(first); f.Idle();
        key(UIEditKey::Down, 0, false, true);
        Check(seek == 3 && f.ui.FocusedId() == first, "an arrow used as a shortcut does not move the focus as well");
        arrows = false; f.Idle(); f.Idle();
        key(UIEditKey::Down, 0, false, true);
        Check(f.ui.FocusedId() != first, "an arrow nobody asked for does");
        f.Press(field); f.Release(field); f.Idle();
        key(0x20); key('O', UI_KEYMOD_CTRL);
        Check(play == 1 && open == 2, "while typing, only keys the field has no use for are shortcuts");
        f.ui.SetFocus(0); f.Idle();
        f.ui.OpenPopup(popup); f.Idle(); key(0x20);
        Check(play == 1, "no shortcuts while a menu is open");
    }

    void ArrowsGoWhereTheyPoint()
    {
        Screen f;
        UIId id[6] = {};
        f.body = [&] {   // a grid of 2 rows and 3 columns, submitted column by column
            for (int x = 0; x < 3; ++x)
                for (int y = 0; y < 2; ++y)
                {
                    f.ui.PushId(x * 2 + y);
                    f.ui.SetNextItemRect(Rect2D(40.f + x * 100.f, 80.f + y * 50.f, 80.f, 30.f));
                    f.ui.Button("x");
                    id[y * 3 + x] = f.ui.LastItemId();
                    f.ui.PopId();
                }
        };
        f.Idle(); f.ui.SetFocus(id[0]); f.Idle();
        f.Nav(UINavigationKey::Right); const bool right = f.ui.FocusedId() == id[1];
        f.Nav(UINavigationKey::Right); const bool right2 = f.ui.FocusedId() == id[2];
        f.Nav(UINavigationKey::Down); const bool down = f.ui.FocusedId() == id[5];
        f.Nav(UINavigationKey::Left); const bool left = f.ui.FocusedId() == id[4];
        f.Nav(UINavigationKey::Up); const bool up = f.ui.FocusedId() == id[1];
        Check(right && right2 && down && left && up, "arrow keys go to the nearest widget in their direction");
        f.ui.SetFocus(id[0]); f.Idle(); f.Nav(UINavigationKey::Next);
        Check(f.ui.FocusedId() == id[3], "Tab still follows the order of the program");
    }

    void SortedAndLongTables()
    {
        Screen f;
        int column = -1, picked = -1, rows = 0, submitted = 0;
        bool descending = false, changed = false, doubled = false;
        Rect2D table, firstRow;
        f.body = [&] {
            f.ui.BeginTable("t", 3, UITable_Borders, 500.f, 200.f);
            f.ui.TableColumn("Name"); f.ui.TableColumn("Length"); f.ui.TableColumn("Note", 0.f, false);
            changed = f.ui.TableHeaderRow(column, descending);
            const auto range = f.ui.TableClipRows(5000);
            submitted = range.end - range.begin;
            for (int i = range.begin; i < range.end; ++i)
            {
                f.ui.PushId(i);
                f.ui.TableNextRow();
                if (f.ui.TableRowSelectable("##row", picked == i)) picked = i;
                if (f.ui.IsItemDoubleClicked()) doubled = true;
                if (i == 0) firstRow = f.ui.LastItemRect();
                f.ui.TableNextColumn(); f.ui.Text(("Film " + std::to_string(i)).c_str());
                f.ui.TableNextColumn(); f.ui.Text("90 min");
                f.ui.TableNextColumn(); f.ui.Text("-");
                f.ui.PopId();
            }
            f.ui.EndTable();
            table = f.ui.LastItemRect();
            rows = range.begin;
        };
        f.Idle(); f.Idle(); f.Idle();
        Check(Near(table.height, 200.f) && Near(table.width, 500.f), "a table of fixed height has that size");
        Check(submitted > 3 && submitted < 20, "of five thousand rows only the visible ones are submitted");
        const Rect2D name = f.Find("Name")->rect, length = f.Find("Length")->rect, note = f.Find("Note")->rect;
        f.Press(name); Check(!changed, "a header waits for the release"); f.Release(name);
        Check(changed && column == 0 && !descending, "a click on a header sorts by it, upwards");
        f.Press(name); f.Release(name);
        Check(changed && column == 0 && descending, "a second click turns the order round");
        f.Press(length); f.Release(length);
        Check(column == 1 && !descending, "another header starts upwards again");
        f.Press(note); f.Release(note);
        Check(column == 1, "a column that cannot be sorted ignores the click");
        const Rect2D third(firstRow.x, firstRow.y + 2 * firstRow.height, firstRow.width, firstRow.height);
        f.Press(third); f.Release(third);
        Check(picked == 2, "a click anywhere in a row selects it");
        f.Reset(); f.At(third); f.input.mouse.leftPressed = f.input.mouse.leftDown = f.input.mouse.leftDoubleClicked = true; f.Frame();
        Check(doubled, "a row answers to a double click");
        f.Release(third);
        const float header = f.Find("Name")->rect.y;
        f.Reset(); f.At(third); f.input.mouse.wheelDelta = -120 * 5; f.Frame(); f.Idle();
        const auto* zero = f.Find("Film 0");
        Check(Near(f.Find("Name")->rect.y, header) && (!zero || zero->rect.y < header + 10.f), "the rows scroll, the header stays");
        for (int i = 0; i < 25; ++i) f.Nav(UINavigationKey::Down);
        bool stuck = f.ui.FocusedId() == 0;
        Check(!stuck && rows > 15, "the keyboard walks down a long table and the table follows");
    }
}
int main(int argc, char** argv)
{
    winfont::SetDefaultBackend(new TestFontBackend());
    if (argc != 2 || !Font_Init(Font_GetDefaultHandle(), 18, argv[1])) return 2;
    g_uiFonts.ui = Font_GetDefaultHandle();
    Trees(); Multiline(); LabelColumnsAndFloatingFill(); RadioAndImages(); Lists(); ScrollingMultiSelect(); Tabs(); Combo(); TooltipAndProgress();
    ColumnsWithComboAndTabs();
    DisabledWidgets(); PlainText(); ItemState(); NumbersWithLimits(); FocusAndScroll(); Tables(); MainMenuAndClose(); RoundTwo();
    FieldKinds(); RepeatAndWindows(); Shortcuts(); ArrowsGoWhereTheyPoint(); SortedAndLongTables();
    std::printf("Core widgets: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
