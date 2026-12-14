// SPDX-License-Identifier: MIT
#define WINFONT_IMPLEMENTATION
#include "joystick.h"   // JOYSTICK_INFO for the platform stubs below
#include "ui_context.h"
#include "ui_text_input.h"
#include "ui_input_mapper_adapter.h"
#include "input_mapper.h"
#include "ui_draw_order.h"
#include <cstdio>
#include <cstdlib>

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
class TestFontBackend : public winfont::IFontBackend {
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
static int failures = 0, checks = 0;
static void Check(bool ok, const char* name) {
    ++checks; if (!ok) ++failures;
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
}
static bool Near(float a, float b) { return std::abs(a - b) < .01f; }
int RunUIContextWidgetTests();
int main(int argc, char** argv) {
    winfont::SetDefaultBackend(new TestFontBackend());
    if (argc != 2 || !Font_Init(Font_GetDefaultHandle(), 18, argv[1])) return 2;
    g_uiFonts.ui = Font_GetDefaultHandle();
    UIInputState input;
    UIContext ui;
    ui.Bind(input, g_uiTheme, g_uiFonts);
    const Rect2D window(0, 0, 600, 500);
    auto begin = [&] { ui.Begin(1.f/60); ui.BeginWindow("Test", window); };
    auto end = [&] { ui.EndWindow(); ui.End(); };
    Check(ui.GetId("hello") == 0xa430d84680aabd0bull, "FNV-1a known vector");
    begin();
    Check(UIContext::VisibleLabel("Save##top") == "Save" && ui.GetId("Save##top") != ui.GetId("Save##bottom"), "hidden suffix separates IDs and hides only text");
    const UIId base = ui.GetId("item");
    ui.PushId(7); const UIId nested = ui.GetId("item"); ui.PopId();
    Check(base != nested && ui.GetId("item") == base, "ID stack restores parent seed");
    const UIId state = ui.GetId("state"); ui.GetState<int>(state) = 42; end();
    begin(); Check(ui.GetState<int>(state) == 42, "state survives between frames"); end();
    begin(); end(); Check(ui.StateCount() == 1, "one absent frame retains state");
    begin(); end(); Check(ui.StateCount() == 0, "two absent frames collect state");

    input.mouse.pos = {30, 70}; input.mouse.leftPressed = input.mouse.leftDown = true;
    begin(); ui.Button("Capture"); const auto capture = ui.LastItemId(); const auto r = ui.LastItemRect();
    Check(ui.ActiveId() == capture && ui.HotId() == capture, "press captures hovered widget"); end();
    input = UIInputState{}; input.mouse.pos = {590,490}; input.mouse.leftReleased = true;
    begin(); Check(!ui.Button("Capture") && ui.ActiveId() == 0, "release outside cancels capture"); end();
    input = UIInputState{}; input.mouse.pos = {(int)r.x+2, (int)r.y+2}; input.mouse.leftPressed = input.mouse.leftDown = true;
    begin(); ui.Button("Capture"); end();
    input.mouse.leftPressed = input.mouse.leftDown = false; input.mouse.leftReleased = true;
    begin(); Check(ui.Button("Capture"), "release inside activates once"); end();
    input = UIInputState{};
    begin(); ui.Button("First"); auto first = ui.LastItemId(); ui.Button("Second"); auto second = ui.LastItemId(); end();
    ui.SetFocus(first); input.pressedNavigationKeys = {UINavigationKey::Down};
    begin(); ui.Button("First"); ui.Button("Second"); Check(ui.FocusedId() == second, "navigation follows submission order"); end();
    input = UIInputState{}; ui.SetFocus(first); ui.SetHeldNavigation({UINavigationKey::Down});
    ui.Begin(.01f); ui.BeginWindow("Test",window); ui.Button("First"); ui.Button("Second"); end();
    Check(ui.FocusedId() == second, "held navigation begins with an edge");
    ui.Begin(.38f); ui.BeginWindow("Test",window); ui.Button("First"); ui.Button("Second"); end();
    Check(ui.FocusedId() == second, "repeat waits initial 0.4 seconds");
    ui.Begin(.01f); ui.BeginWindow("Test",window); ui.Button("First"); ui.Button("Second"); end();
    Check(ui.FocusedId() == first, "repeat fires at 0.4 seconds");
    ui.Begin(.08f); ui.BeginWindow("Test",window); ui.Button("First"); ui.Button("Second"); end();
    Check(ui.FocusedId() == second, "repeat interval is 0.08 seconds"); ui.SetHeldNavigation({});
    begin(); end(); Check(ui.FocusedId() == 0, "disappearing focused widget relinquishes focus");

    input = UIInputState{};
    begin(); ui.Button("Anchor"); const UIId popup = ui.GetId("Popup"); ui.OpenPopup(popup);
    input.mouse.leftPressed = true;
    Check(ui.BeginPopup(popup), "opened popup begins");
    ui.Button("Inside"); Check(ui.ActiveId() == 0, "popup ignores opening press"); ui.EndPopup(); end();
    input = UIInputState{}; input.mouse.pos = {1900,1000}; input.mouse.leftPressed = true;
    begin(); Check(!ui.IsPopupOpen(popup) && input.inputConsumed, "outside click closes popup and is consumed");
    Check(!ui.Button("Under" ) && ui.ActiveId() == 0, "dismissal click cannot activate below"); end();
    input = UIInputState{};
    begin(); ui.OpenPopup(popup); ui.BeginPopup(popup); const UIId child = ui.GetId("Nested"); ui.OpenPopup(child); ui.EndPopup(); end();
    input.pressedNavigationKeys = {UINavigationKey::Cancel};
    begin(); Check(ui.PopupCount() == 1 && ui.IsPopupOpen(popup), "Escape closes only top popup");
    if(ui.BeginPopup(popup)) ui.EndPopup(); end();
    input = UIInputState{};
    begin(); ui.BeginPopupModal(popup, "Modal"); ui.EndPopup(); end();
    input.mouse.leftPressed = true; input.mouse.pos = {1800,1000};
    begin(); Check(ui.IsPopupOpen(popup) && input.inputConsumed, "modal blocks outside click without closing");
    ui.BeginPopupModal(popup,"Modal"); ui.CloseCurrentPopup(); ui.EndPopup(); end();

    input = UIInputState{};
    begin(); ui.Button("one"); const auto one = ui.LastItemRect(); ui.SameLine(11); ui.Button("two"); const auto two = ui.LastItemRect();
    Check(Near(two.x,one.x+one.width+11) && Near(two.y,one.y), "SameLine positions from prior rectangle");
    ui.BeginColumns(2); ui.SetNextItemWidth(-1); ui.Button("left"); auto left=ui.LastItemRect(); ui.NextColumn(); ui.SetNextItemWidth(-1); ui.Button("right"); auto right=ui.LastItemRect();
    Check(right.x>left.x && Near(left.y,right.y) && left.width>0 && right.width>0, "columns fill available width independently"); ui.EndColumns();
    ui.Label("Measured label"); auto measured = ui.LastItemRect();
    Check(Near(measured.width,Font_MeasureTextWidthScaled(g_uiFonts.ui,"Measured label",1)), "label measurement uses actual draw font");
    ui.BeginChild("List",Vec2(300,100)); auto clip=ui.ClipList(10000,30); Check(clip.begin==0 && clip.end<=5, "clipper builds only visible rows");
    for(int i=clip.begin;i<clip.end;++i) ui.Selectable(("Row "+std::to_string(i)).c_str());
    ui.EndList(10000,30); ui.EndChild(); end();

    // Popups escape the viewport that contains their anchor, for both drawing
    // and hit testing. Closing restores the surrounding clip exactly.
    begin(); ui.BeginChild("Clipped",Vec2(220,60)); ui.Button("Anchor");
    auto escaped=ui.GetId("Escaped"); ui.OpenPopup(escaped); ui.BeginPopup(escaped);
    Check(input.hitClips.empty(), "popup escapes ancestor input clips");
    ui.EndPopup(); Check(input.hitClips.size()==1,"popup restores child input clip");
    ui.EndChild(); end();
    // The opening frame only measures (hidden); check the visible frame. Popup
    // content may be clipped by the popup's own panel, never by the child.
    begin(); ui.BeginChild("Clipped",Vec2(220,60)); ui.Button("Anchor");
    if(ui.BeginPopup(escaped)) { ui.Button("Inside"); ui.EndPopup(); }
    ui.EndChild(); end();
    UIDrawOrder popupOrder; popupOrder.Build(ui.DrawList()); bool popupUnclipped=true; int popupRects=0;
    UIClipRect backing;
    for(size_t i=0;i<ui.DrawList().Size();++i) {
        const auto& cmd=ui.DrawList().Commands()[i];
        if(cmd.stackLevel==UIDrawLayer::Overlay && cmd.type==UIDrawCommandType::Rect) {
            const int clip=popupOrder.ClipOf(i);
            if(popupRects++==0) { backing=UIClipRect(cmd.rect.rect); popupUnclipped=clip==-1; continue; }
            const UIClipRect c=clip==-1 ? backing : popupOrder.ClipRect(clip);
            popupUnclipped=popupUnclipped && c.x==backing.x && c.y==backing.y && c.w==backing.w && c.h==backing.h;
        }
    }
    Check(popupRects>1 && popupUnclipped,"popup backing escapes ancestor draw clips");
    input=UIInputState{}; input.pressedNavigationKeys={UINavigationKey::Cancel}; begin(); end();

    input=UIInputState{};
    ui.Begin(.016f); ui.BeginWindow("Edge",Rect2D(1790,960,120,100)); ui.Button("Anchor");
    auto edge=ui.GetId("Edge popup"); ui.OpenPopup(edge); ui.BeginPopup(edge); ui.Button("Edge item");
    auto edgeRect=ui.LastItemRect(); Check(edgeRect.x>=0 && edgeRect.y>=0 && edgeRect.x+edgeRect.width<=1920 && edgeRect.y+edgeRect.height<=1080,"popup flips and clamps at canvas edge");
    ui.CloseCurrentPopup(); ui.EndPopup(); ui.EndWindow(); ui.End();

    // Right-arrow on a submenu must be claimed before navigation advances.
    input=UIInputState{};
    begin(); ui.Button("Menu anchor"); auto menus=ui.GetId("Menus"); ui.OpenPopup(menus);
    ui.BeginPopup(menus); ui.BeginMenu("Examples"); auto examples=ui.LastItemId(); ui.Button("After"); ui.EndPopup(); end();
    ui.SetFocus(examples); input=UIInputState{}; input.pressedNavigationKeys={UINavigationKey::Right};
    begin(); ui.BeginPopup(menus); bool submenu=ui.BeginMenu("Examples");
    Check(submenu,"right arrow opens focused submenu instead of advancing");
    if(submenu) { ui.CloseCurrentPopup(); ui.EndMenu(); }
    ui.CloseCurrentPopup(); ui.EndPopup(); end();

    input=UIInputState{};
    begin(); ui.BeginMenuBar(); ui.BeginMenu("File"); const auto menuFile=ui.LastItemRect();
    ui.BeginMenu("Edit"); ui.BeginMenu("Help"); const auto menuEdit=ui.LastItemRect(); ui.EndMenuBar(); end();
    input.mouse.pos={(int)menuFile.x+2,(int)menuFile.y+2}; input.mouse.leftPressed=input.mouse.leftDown=true;
    begin(); ui.BeginMenuBar(); ui.BeginMenu("File"); ui.BeginMenu("Edit"); ui.EndMenuBar(); end();
    input.mouse.leftPressed=input.mouse.leftDown=false; input.mouse.leftReleased=true;
    begin(); ui.BeginMenuBar(); if(ui.BeginMenu("File")) { ui.MenuItem("New"); ui.EndMenu(); }
    ui.BeginMenu("Edit"); ui.BeginMenu("Help"); const auto menuEditOpen=ui.LastItemRect();
    Check(Near(menuEdit.x,menuEditOpen.x) && Near(menuEdit.y,menuEditOpen.y),"opening a menu preserves following menu-bar positions");
    ui.EndMenuBar(); end();

    input=UIInputState{}; input.pressedNavigationKeys={UINavigationKey::Cancel}; begin(); end();
    input=UIInputState{};
    begin(); auto removed=ui.GetId("Removed"); ui.OpenPopup(removed); ui.BeginPopupModal(removed,"Removed"); ui.EndPopup(); end();
    input=UIInputState{}; begin(); end();
    Check(ui.PopupCount()==0,"unsubmitted popup relinquishes invisible input ownership");

    input=UIInputState{};
    begin(); auto editing=ui.GetId("Editing popup"); ui.OpenPopup(editing); ui.BeginPopupModal(editing,"Editor");
    std::string popupText="abc"; ui.InputText("Text",popupText); auto textId=ui.LastItemId(); ui.EndPopup(); end();
    input=UIInputState{}; ui.SetFocus(textId);
    input.pressedNavigationKeys={UINavigationKey::Back};
    input.textEvents={{UITextInputEvents::EventType::EditKey,0x23},{UITextInputEvents::EventType::EditKey,0x08}};
    begin(); bool editorOpen=ui.BeginPopupModal(editing,"Editor");
    if(editorOpen) { ui.InputText("Text",popupText); ui.EndPopup(); }
    Check(editorOpen && popupText=="ab", "Backspace edits focused popup text without dismissing it"); end();

    UINavigationEvents::Clear();
    UINavigationEvents::Push(UINavigationKey::Down,false);
    UINavigationEvents::Push(UINavigationKey::Down,true);
    std::vector<UINavigationKey> allKeys, edgeKeys;
    UINavigationEvents::DrainFrame(allKeys,edgeKeys);
    Check(allKeys.size()==2 && edgeKeys.size()==1,"native repeat remains in legacy queue but not context edges");
    input=UIInputState{}; input.pressedNavigationKeys={UINavigationKey::Cancel};
    begin(); end(); input=UIInputState{};
    begin(); ui.Button("Repeat A"); auto repeatA=ui.LastItemId(); ui.Button("Repeat B"); auto repeatB=ui.LastItemId(); end();
    ui.SetFocus(repeatA); input.navigationEdgesAvailable=true;
    input.navigationEdges={UINavigationKey::Down}; input.heldNavigationKeys={UINavigationKey::Down};
    begin(); ui.Button("Repeat A"); ui.Button("Repeat B"); end();
    input.navigationEdges.clear(); input.pressedNavigationKeys={UINavigationKey::Down};
    begin(); ui.Button("Repeat A"); ui.Button("Repeat B");
    Check(ui.FocusedId()==repeatB,"native typematic event cannot bypass the context repeat delay"); end();
    // Shift+Tab is its own ui_prev binding and the mapper keeps plain Tab
    // (ui_next) silent while it is held, so the mapper alone must reverse.
    static const InputActionSpec tabSpecs[] = {
        { "ui_next", "ui", "Next", false, "key:tab" },
        { "ui_prev", "ui", "Prev", false, "key:shift+tab" },
    };
    InputMapper mapper; mapper.Initialize(1); mapper.RegisterActions(tabSpecs, 2);
    InputSnapshot neutralKeys, shiftTab;
    shiftTab.key[0x09]=true; shiftTab.key[kInputKeyLShift]=true;
    mapper.Update(neutralKeys,.016f); mapper.Update(shiftTab,.016f);
    UIInputMapperAdapter_Install(&mapper); ui.SetFocus(repeatB);
    input=UIInputState{}; input.navigationEdgesAvailable=true; UIInputMapperAdapter_Fill(input);
    begin(); ui.Button("Repeat A"); ui.Button("Repeat B");
    Check(ui.FocusedId()==repeatA,"Shift Tab reverses through the mapper's ui_prev binding"); end();
    UIInputMapperAdapter_Install(nullptr); input=UIInputState{};

    // Popups size to their contents: a 15-item menu fits on the canvas, and its
    // last item is inside the panel, so clicking it activates instead of
    // counting as an outside click.
    input=UIInputState{};
    const UIId longMenu=ui.GetId("Long menu");
    Rect2D lastMenuItem; bool lastMenuClicked=false; bool longMenuDrew=false;
    auto overlayCommands=[&] {
        int n=0;
        for(const auto& cmd:ui.DrawList().Commands()) if(cmd.stackLevel==UIDrawLayer::Overlay) ++n;
        return n;
    };
    auto longMenuFrame=[&] {
        input.inputConsumed=false;  // UIInputState::BeginFrame does this per frame
        begin();
        if(ui.BeginPopup(longMenu)) {
            for(int i=0;i<15;++i) {
                ui.PushId(i); const bool c=ui.MenuItem("Item");
                if(i==14) { lastMenuItem=ui.LastItemRect(); lastMenuClicked=c; }
                ui.PopId();
            }
            ui.EndPopup();
        }
        end();
        longMenuDrew=overlayCommands()>0;
    };
    begin(); ui.Button("Long anchor"); ui.OpenPopup(longMenu); end();
    longMenuFrame();
    Check(ui.IsPopupOpen(longMenu) && !longMenuDrew, "popup is hidden on its measuring frame");
    longMenuFrame();
    Check(longMenuDrew && lastMenuItem.y+lastMenuItem.height<=1080, "long popup fits its contents on the canvas");
    input.mouse.pos={(int)(lastMenuItem.x+5),(int)(lastMenuItem.y+lastMenuItem.height/2)};
    input.mouse.leftPressed=input.mouse.leftDown=true; longMenuFrame();
    const bool openAfterPress=ui.IsPopupOpen(longMenu);
    input.mouse.leftPressed=input.mouse.leftDown=false; input.mouse.leftReleased=true; longMenuFrame();
    Check(openAfterPress && lastMenuClicked && !ui.IsPopupOpen(longMenu), "last item of a long popup activates");

    // One outside click dismisses a whole popup chain, and is consumed.
    input=UIInputState{};
    const UIId chainParent=ui.GetId("Chain parent"), chainChild=ui.GetId("Chain child");
    Rect2D chainParentItem; bool chainParentClicked=false;
    auto chainFrame=[&](bool openChild) {
        input.inputConsumed=false;  // UIInputState::BeginFrame does this per frame
        begin();
        if(ui.BeginPopup(chainParent)) {
            chainParentClicked=ui.Button("Parent item"); chainParentItem=ui.LastItemRect();
            if(openChild) ui.OpenPopup(chainChild);
            if(ui.BeginPopup(chainChild)) { ui.Button("Leaf"); ui.EndPopup(); }
            ui.EndPopup();
        }
        end();
    };
    auto openChain=[&] {
        input=UIInputState{};
        begin(); ui.Button("Chain anchor"); ui.OpenPopup(chainParent); end();
        chainFrame(true); chainFrame(false); chainFrame(false);
    };
    openChain();
    const size_t chainOpen=ui.PopupCount();
    input.mouse.pos={1900,1060}; input.mouse.leftPressed=input.mouse.leftDown=true;
    chainFrame(false);
    Check(chainOpen==2 && ui.PopupCount()==0 && input.inputConsumed, "one outside click closes the whole popup chain");

    // A click on the parent closes the child and reaches the parent's item.
    openChain();
    input.mouse.pos={(int)chainParentItem.x+2,(int)chainParentItem.y+2};
    input.mouse.leftPressed=input.mouse.leftDown=true; chainFrame(false);
    const bool childClosed=!ui.IsPopupOpen(chainChild) && ui.IsPopupOpen(chainParent);
    input.mouse.leftPressed=input.mouse.leftDown=false; input.mouse.leftReleased=true; chainFrame(false);
    Check(childClosed && chainParentClicked, "click in parent closes child and activates parent item");
    input=UIInputState{}; input.pressedNavigationKeys={UINavigationKey::Cancel}; begin(); end();

    // Reusing an ID with another state type replaces the state, never throws.
    input=UIInputState{};
    begin(); const UIId sharedId=ui.GetId("Shared state"); ui.GetState<int>(sharedId)=5;
    bool replaced=false;
    try { replaced=ui.GetState<float>(sharedId)==0.f && ui.GetState<int>(sharedId)==0; } catch(...) {}
    Check(replaced, "state type change replaces the entry instead of throwing"); end();

    failures += RunUIContextWidgetTests();
    std::printf("UI context tests: %d core checks, %d failure(s)\n",checks,failures);
    return failures ? 1 : 0;
}
