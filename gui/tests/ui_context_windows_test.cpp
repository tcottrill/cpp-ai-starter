// SPDX-License-Identifier: MIT
#define WINFONT_IMPLEMENTATION
#include "joystick.h"   // JOYSTICK_INFO for the platform stubs below
#include "ui_context.h"
#include "ui_text_input.h"
#include "ui_tooltip.h"
#include "ui_style_editor.h"
#include "ui_skin_file.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

#ifndef UI_TEST_REAL_SKIN_SOURCES
ScreenTheme g_screenTheme;
#endif
UIDrawList g_uiDrawList;
UIInputState g_uiInput;
#ifndef UI_TEST_REAL_SKIN_SOURCES
UITheme g_uiTheme = MakeDefaultUITheme();
#endif
UIFontSet g_uiFonts;
unsigned char key[256]{};
int mouse_b = 0;
int num_joysticks = 0;
JOYSTICK_INFO joy[MAX_JOYSTICKS]{};
int poll_joystick() { return 0; }
long GetMouseWheel() { return 0; }
#ifndef UI_TEST_REAL_SKIN_SOURCES
// The style editor draws skin art and saves skins; this suite has no atlases or skin files.
bool UIAtlas_FindRegion(const std::string&, const std::string&, UIAtlasRegion&) { return false; }
bool UIAtlas_IsRegistered(const std::string&) { return false; }
std::vector<std::string> UIAtlas_RegionNames(const std::string&) { return {}; }
bool UISkin_Info(const std::string&, UISkinInfo&) { return false; }
bool UISkin_LoadFile(const std::string&, UISkinMessages*) { return false; }
bool UISkin_SaveFile(const std::string&, const ScreenTheme&, const std::string&, const std::vector<UISkinAtlasRef>&, std::string* error)
{ if (error) *error = "no skin files in this test"; return false; }
#endif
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

#include "ui_platform.h"
#include "ui_draw_order.h"
#include <filesystem>
#include <fstream>
#include <limits>
namespace {
int checks = 0, failures = 0;
void Check(bool ok, const char* label) { ++checks; if (!ok) ++failures; std::printf("%s: %s\n", ok ? "PASS" : "FAIL", label); }
bool Near(float a, float b) { return std::abs(a-b)<.1f; }
constexpr unsigned flags = UIWindow_Movable | UIWindow_Resizable | UIWindow_Collapsible | UIWindow_NoSavedLayout;
struct Platform : UIPlatform {
    UIMouseCursor cursor = UIMouseCursor::Arrow;
    bool GetClipboardText(std::string&) override { return false; }
    bool SetClipboardText(const std::string&) override { return false; }
    void SetMouseCursor(UIMouseCursor c) override { cursor=c; }
    float DoubleClickSeconds() override { return .5f; }
};
struct Fixture {
    UIContext ui;
    UIInputState input;
    Fixture() { ui.Bind(input,g_uiTheme,g_uiFonts); ui.SetLayoutPath("fixture-layout.json"); }
    void Frame(int x=-100,int y=-100,bool press=false,bool down=false,bool release=false) {
        input=UIInputState{};
        input.mouse.pos={x,y}; input.mouse.leftPressed=press; input.mouse.leftDown=down; input.mouse.leftReleased=release;
        ui.Begin(.016f);
    }
    bool Window(unsigned f=flags) { return ui.BeginWindow("Window",Rect2D(100,100,300,250),f); }
    void End() { ui.EndWindow(); ui.End(); }
};
void Movement() {
    Fixture f; f.Frame(); f.Window(); f.End();
    f.Frame(200,115,true,true); f.Window(); f.End();
    f.Frame(250,150,false,true); f.Window(); f.End();
    auto r=f.ui.WindowRect("Window"); Check(Near(r.x,150)&&Near(r.y,135),"title drag moves window");
    f.Frame(250,150,false,false,true); f.Window(); f.End();
    for(int i=0;i<4;++i) { f.Frame(); f.ui.End(); }
    f.Frame(); f.Window(); f.End();
    Check(Near(f.ui.WindowRect("Window").x,150),"window state survives absent frames");
    f.Frame(); f.ui.SetNextWindowRect(Rect2D(20,30,320,240)); f.Window(); f.End();
    Check(Near(f.ui.WindowRect("Window").x,20),"one shot rect overrides state");
    f.Frame(); f.Window(); f.End(); Check(Near(f.ui.WindowRect("Window").x,20),"default rect does not override state");
}
void Resize() {
    const int points[8][2]={{100,200},{400,200},{200,100},{200,350},{100,100},{400,100},{100,350},{400,350}};
    for(int i=0;i<8;++i) {
        Fixture f; f.Frame(); f.Window(); f.End();
        int x=points[i][0],y=points[i][1]; f.Frame(x,y,true,true); f.Window(); f.End();
        f.Frame(x+20,y+20,false,true); f.Window(); f.End();
        auto r=f.ui.WindowRect("Window");
        const bool horizontal=i<2||i>=4, vertical=i>=2;
        Check((!horizontal||!Near(r.width,300))&&(!vertical||!Near(r.height,250)),"edge/corner resize changes expected axes");
    }
    Fixture f; f.Frame(); f.ui.SetNextWindowMinSize(Vec2(180,140)); f.Window(); f.End();
    f.Frame(400,350,true,true); f.Window(); f.End(); f.Frame(0,0,false,true); f.Window(); f.End();
    auto r=f.ui.WindowRect("Window"); Check(r.width>=180&&r.height>=140,"resize minimum persists");
    f.Frame(); f.ui.SetNextWindowRect(Rect2D(9000,9000,300,250)); f.Window(); f.End();
    r=f.ui.WindowRect("Window"); Check(r.x<1920&&r.y<1080,"title remains reachable after clamp");
}
void CollapseAndSize() {
    Fixture f; f.Frame(); f.Window(); f.ui.Button("Body"); f.End();
    f.Frame(115,115,true,true); bool open=f.Window(); if(open) f.ui.Button("Body"); f.End();
    Check(!open&&f.ui.IsWindowCollapsed("Window"),"collapse returns false and retains collapsed state");
    bool body=false; for(const auto& c:f.ui.DrawList().Commands()) if(c.type==UIDrawCommandType::Text&&c.text.text=="Body") body=true;
    Check(!body,"collapsed body emits no commands");
    Fixture a; a.Frame(); a.Window(UIWindow_AutoSize|UIWindow_NoSavedLayout); a.ui.Label("Small"); a.End();
    auto r=a.ui.WindowRect("Window"); Check(r.width<300&&r.height<250,"auto size measures body");
    Fixture legacy; legacy.Frame(); legacy.Window(0); legacy.ui.Button("Legacy");
    Check(legacy.ui.LastItemRect().x>=100,"flags zero preserves argument and unmodified flow"); legacy.End();
}
void Cursors() {
    Platform p; UIPlatform_Set(&p); Fixture f; f.Frame(); f.Window(); f.End();
    f.Frame(200,115); f.Window(); f.End(); Check(p.cursor==UIMouseCursor::Move,"title cursor request");
    f.Frame(100,200); f.Window(); f.End(); Check(p.cursor==UIMouseCursor::ResizeH,"horizontal resize cursor request");
    f.Frame(200,350); f.Window(); f.End(); Check(p.cursor==UIMouseCursor::ResizeV,"vertical resize cursor request");
    const auto at=[&](int x,int y) { f.Frame(x,y); f.Window(); f.End(); return p.cursor; };
    Check(at(400,350)==UIMouseCursor::ResizeNWSE&&at(100,100)==UIMouseCursor::ResizeNWSE,"diagonal cursor at the bottom right and top left corners");
    Check(at(400,100)==UIMouseCursor::ResizeNESW&&at(100,350)==UIMouseCursor::ResizeNESW,"diagonal cursor at the top right and bottom left corners");
    Check(at(380,350)==UIMouseCursor::ResizeNWSE&&at(400,330)==UIMouseCursor::ResizeNWSE&&at(388,338)==UIMouseCursor::ResizeNWSE,"the corner reaches along both edges and inside");
    Check(at(370,350)==UIMouseCursor::ResizeV&&at(400,320)==UIMouseCursor::ResizeH,"beyond the corner an edge resizes one way");
    f.Frame(388,338,true,true); f.Window(); f.End(); f.Frame(418,358,false,true); f.Window(); f.End();
    auto r=f.ui.WindowRect("Window"); Check(Near(r.width,330)&&Near(r.height,270)&&p.cursor==UIMouseCursor::ResizeNWSE,"dragging inside the corner resizes both axes");
    UIPlatform_Set(nullptr);
}
void Stacking() {
    Fixture f; UIId a=0,b=0; bool ac=false,bc=false;
    auto submit=[&]() { f.ui.BeginWindow("A",Rect2D(100,100,300,250),flags); ac=f.ui.Button("A button"); a=f.ui.LastItemId(); f.ui.EndWindow();
        f.ui.BeginWindow("B",Rect2D(100,100,300,250),flags); bc=f.ui.Button("B button"); b=f.ui.LastItemId(); f.ui.EndWindow(); f.ui.End(); };
    f.Frame(); submit(); f.Frame(130,155,true,true); submit();
    Check(f.ui.ActiveId()==b&&f.ui.ActiveId()!=a,"only front window receives overlapping press");
    f.Frame(130,155,false,false,true); submit(); Check(!ac&&bc,"only front button receives release");
    f.Frame(); f.ui.SetNextWindowRect(Rect2D(50,50,300,250)); submit();
    f.Frame(70,70,true,true); submit();
    UIDrawOrder order; order.Build(f.ui.DrawList());
    std::string last; for(size_t i=0;i<order.Size();++i) { const auto& c=order.At(f.ui.DrawList(),i); if(c.type==UIDrawCommandType::Text) last=c.text.text; }
    Check(last=="A button","click to front overrides submission order");
    f.input=UIInputState{}; f.input.pressedNavigationKeys={UINavigationKey::Next}; f.ui.SetFocus(a); f.ui.Begin(.016f); submit(); Check(f.ui.FocusedId()==a,"navigation cycles inside focused window");
}
void Persistence() {
    std::filesystem::remove("saved.json");
    { Fixture f; f.ui.SetLayoutPath("saved.json"); f.Frame(); f.ui.SetNextWindowRect(Rect2D(20,30,310,220)); f.Window(UIWindow_Movable); f.End();
      Check(!std::filesystem::exists("saved.json"),"layout writes are debounced"); Check(f.ui.FlushLayout(),"explicit atomic layout flush"); }
    { Fixture f; f.ui.SetLayoutPath("saved.json"); f.Frame(); f.Window(UIWindow_Movable); f.End(); Check(Near(f.ui.WindowRect("Window").x,20),"saved layout round trip"); }
    { std::ofstream("saved.json")<<"{broken"; Fixture f; f.ui.SetLayoutPath("saved.json"); f.Frame(); f.Window(UIWindow_Movable); f.End(); Check(Near(f.ui.WindowRect("Window").x,100),"corrupt layout ignored"); }
    { Fixture f; f.ui.SetLayoutPath("nosave.json"); f.Frame(); f.Window(); f.End(); f.ui.FlushLayout(); Check(!std::filesystem::exists("nosave.json"),"NoSavedLayout does not write"); }
    std::filesystem::remove("saved.json");
    { Fixture f; f.ui.SetLayoutPath("saved.json"); f.Frame(); f.Window(UIWindow_Movable); f.End(); }
    Check(std::filesystem::exists("saved.json"),"shutdown flush saves pending changes");
    { std::ofstream("saved.json")<<"{\"windows\":{\""<<Fixture{}.ui.GetId("Window")<<"\":{\"x\":1e99,\"y\":-9999,\"width\":300,\"height\":220,\"collapsed\":false}}}";
      Fixture f; f.ui.SetLayoutPath("saved.json"); f.Frame(); f.Window(UIWindow_Movable); f.End(); auto r=f.ui.WindowRect("Window"); Check(Near(r.x,100)&&Near(r.y,100),"nonfinite layout entry ignored safely"); }
}
void ScrollPopupAndLegacy() {
    Fixture f;
    Rect2D first;
    UIId firstId=0, secondId=0, legacyId=0;
    bool legacyClick=false;
    float legacyValue=0.f;
    const auto popup=f.ui.GetId("Popup");
    auto submit=[&](bool showPopup=false) {
        f.ui.BeginWindow("Legacy",Rect2D(100,100,300,250)); f.ui.SliderFloat("##legacy-slider",legacyValue,0.f,1.f); legacyClick=f.ui.Button("Legacy button"); legacyId=f.ui.LastItemId(); f.ui.EndWindow();
        f.Window(); f.ui.Button("First"); first=f.ui.LastItemRect(); firstId=f.ui.LastItemId();
        f.ui.BeginChild("Nested",Vec2(160,100)); f.ui.Button("Nested button"); secondId=f.ui.LastItemId(); f.ui.EndChild();
        for(int i=0;i<12;++i) f.ui.Button(("row"+std::to_string(i)).c_str());
        if(showPopup) f.ui.OpenPopup(popup);
        if(f.ui.BeginPopup(popup)) { f.ui.Button("Popup button"); f.ui.EndPopup(); }
        f.ui.EndWindow(); f.ui.End();
    };
    f.Frame(); submit();
    UIDrawOrder mixedOrder; mixedOrder.Build(f.ui.DrawList());
    size_t lastLegacy=0,firstStateful=mixedOrder.Size();
    for(size_t i=0;i<mixedOrder.Size();++i) { const auto& c=mixedOrder.At(f.ui.DrawList(),i); if(c.type==UIDrawCommandType::ClipPop||c.type==UIDrawCommandType::ClipPush) continue; if(c.stackSeq<0x80000000u) lastLegacy=i; else firstStateful=std::min(firstStateful,i); }
    Check(lastLegacy<firstStateful,"legacy and stateful scopes never interleave by widget layer");
    f.Frame(160,155,true,true); submit();
    Check(f.ui.ActiveId()==firstId&&f.ui.ActiveId()!=legacyId,"stateful front blocks earlier legacy press");
    Check(Near(legacyValue,0),"covered legacy slider cannot mutate on overlapping press");
    f.Frame(160,155,false,false,true); submit(); Check(!legacyClick,"covered legacy button does not receive release");
    f.input=UIInputState{}; f.input.pressedNavigationKeys={UINavigationKey::Next}; f.ui.SetFocus(firstId); f.ui.Begin(.016f); submit();
    Check(f.ui.FocusedId()==secondId,"navigation remains window scoped across child scopes");
    const float initialY=first.y;
    f.Frame(200,210); f.input.mouse.wheelDelta=-120; submit();
    Check(first.y<initialY,"window body uses shared wheel scrolling");
    f.Frame(); submit(true); f.Frame(); submit();
    UIDrawOrder order; order.Build(f.ui.DrawList()); bool popupAbove=false;
    for(size_t i=0;i<order.Size();++i) { const auto& c=order.At(f.ui.DrawList(),i); if(c.type==UIDrawCommandType::Text&&c.text.text=="Popup button") popupAbove=c.stackLevel>=UIDrawLayer::Overlay; }
    Check(popupAbove,"popup remains above ranked window stacking scopes");
}
void AdditionalPersistence() {
    std::filesystem::remove("debounce.json");
    Fixture f; f.ui.SetLayoutPath("debounce.json");
    f.Frame(); f.Window(UIWindow_Movable); f.End();
    for(int i=0;i<35;++i) { f.Frame(); f.Window(UIWindow_Movable); f.End(); }
    Check(std::filesystem::exists("debounce.json"),"idle layout changes automatically flush after debounce");
    const auto id=f.ui.GetId("Window");
    { std::ofstream out("clamp.json"); out<<"{\"windows\":{\""<<id<<"\":{\"x\":9999,\"y\":9999,\"width\":300,\"height\":220,\"collapsed\":true}}}"; }
    Fixture loaded; loaded.ui.SetLayoutPath("clamp.json"); loaded.Frame(); bool visible=loaded.Window(UIWindow_Collapsible); loaded.End();
    const auto r=loaded.ui.WindowRect("Window"); Check(r.x<=1856&&r.y<1080&&!visible,"saved off canvas layout clamps and restores collapse");
    Fixture ignored; ignored.ui.SetLayoutPath("clamp.json"); ignored.Frame(); ignored.Window(flags); ignored.End();
    Check(Near(ignored.ui.WindowRect("Window").x,100)&&!ignored.ui.IsWindowCollapsed("Window"),"NoSavedLayout skips existing saved geometry");
    Fixture titleless; titleless.Frame(); titleless.Window(UIWindow_NoTitleBar|UIWindow_NoSavedLayout); titleless.ui.Button("Top");
    Check(titleless.ui.LastItemRect().y<130,"NoTitleBar reclaims title space"); titleless.End();
    bool title=false; for(const auto& c:titleless.ui.DrawList().Commands()) if(c.type==UIDrawCommandType::Text&&c.text.text=="Window") title=true;
    Check(!title,"NoTitleBar emits no title text");
    Fixture mixed; mixed.ui.SetLayoutPath("mixed.json"); mixed.Frame(); mixed.Window(); mixed.ui.EndWindow();
    mixed.ui.BeginWindow("Saved sibling",Rect2D(500,100,300,250),UIWindow_Movable); mixed.ui.EndWindow(); mixed.ui.End(); mixed.ui.FlushLayout();
    std::ifstream stream("mixed.json"); std::string contents((std::istreambuf_iterator<char>(stream)),std::istreambuf_iterator<char>());
    Check(contents.find(std::to_string(mixed.ui.GetId("Window")))==std::string::npos,"NoSavedLayout entry omitted when sibling triggers save");
}
void Robustness() {
    Fixture f; f.Frame(); f.Window(); f.End();
    f.Frame(); const float inf=std::numeric_limits<float>::infinity(); f.ui.SetNextWindowRect(Rect2D(inf,0,10,10)); f.ui.SetNextWindowMinSize(Vec2(inf,inf)); f.Window(); f.End();
    Check(Near(f.ui.WindowRect("Window").x,100)&&Near(f.ui.WindowRect("Window").width,300),"nonfinite one shot rect/minimum ignored");
    f.Frame(200,115,true,true); f.Window(); f.End(); f.Frame(240,140,false,true); f.ui.End(); f.Frame(900,900,false,true); f.ui.End();
    f.Frame(); f.Window(); f.End(); Check(f.ui.WindowRect("Window").x<200,"absent window cancels title capture");
    Fixture title; title.Frame(); title.ui.BeginWindow("A particularly long window title",Rect2D(100,100,10,10),flags); title.ui.EndWindow(); title.ui.End();
    Check(title.ui.WindowRect("A particularly long window title").width>250,"minimum includes measured title and toggle width");
    Fixture changing; changing.Frame(); changing.Window(); changing.End(); changing.Frame(115,115,true,true); changing.Window(); changing.End();
    changing.Frame(); const bool open=changing.Window(UIWindow_NoTitleBar|UIWindow_Collapsible|UIWindow_NoSavedLayout); changing.End();
    Check(open&&!changing.ui.IsWindowCollapsed("Window"),"titleless flag clears inaccessible collapse state");
    Fixture uncollapse; uncollapse.Frame(); uncollapse.Window(); uncollapse.End(); uncollapse.Frame(115,115,true,true); uncollapse.Window(); uncollapse.End();
    uncollapse.Frame(); const bool expanded=uncollapse.Window(UIWindow_Movable|UIWindow_NoSavedLayout); uncollapse.End();
    Check(expanded&&!uncollapse.ui.IsWindowCollapsed("Window"),"removing Collapsible clears inaccessible collapse state");
    Fixture retry; retry.ui.SetLayoutPath("not-created/layout.json"); retry.Frame(); retry.Window(UIWindow_Movable); retry.End();
    Check(!retry.ui.FlushLayout(),"atomic write failure is reported without losing dirty layout");
    std::filesystem::create_directory("not-created"); Check(retry.ui.FlushLayout(),"failed layout save retries successfully");
    std::filesystem::remove("not-created/layout.json"); std::filesystem::remove("not-created");
}
void FocusTransfer() {
    Fixture f;
    UIId legacyFirst=0,legacySecond=0,windowFirst=0,windowSecond=0;
    auto submit=[&]() {
        f.ui.BeginWindow("Legacy",Rect2D(100,100,300,250)); f.ui.Button("First"); legacyFirst=f.ui.LastItemId(); f.ui.Button("Second"); legacySecond=f.ui.LastItemId(); f.ui.EndWindow();
        f.ui.BeginWindow("Enhanced",Rect2D(500,100,300,250),flags); f.ui.Button("First"); windowFirst=f.ui.LastItemId(); f.ui.Button("Second"); windowSecond=f.ui.LastItemId(); f.ui.EndWindow(); f.ui.End();
    };
    f.Frame(); submit(); f.Frame(530,155,true,true); submit(); f.Frame(530,155,false,false,true); submit();
    f.Frame(130,155,true,true); submit(); f.Frame(130,155,false,false,true); submit();
    f.input=UIInputState{}; f.input.pressedNavigationKeys={UINavigationKey::Next}; f.ui.Begin(.016f); submit();
    Check(f.ui.FocusedId()==legacySecond,"clicking legacy control transfers window navigation ownership");
    f.ui.SetFocus(windowFirst); f.input=UIInputState{}; f.input.pressedNavigationKeys={UINavigationKey::Next}; f.ui.Begin(.016f); submit();
    Check(f.ui.FocusedId()==windowSecond,"SetFocus transfers navigation owner into stateful window");
    f.Frame(530,155,true,true); submit(); f.Frame(530,155,false,false,true); submit();
    f.ui.SetFocus(legacyFirst); f.input=UIInputState{}; f.input.pressedNavigationKeys={UINavigationKey::Next}; f.ui.Begin(.016f); submit();
    Check(f.ui.FocusedId()==legacySecond,"SetFocus transfers navigation owner back to legacy controls");
}
void Clipping() {
    Fixture f; Rect2D first; UIId firstId=0;
    auto submit=[&]() { f.Window(UIWindow_NoSavedLayout); f.ui.Button("First"); first=f.ui.LastItemRect(); firstId=f.ui.LastItemId(); for(int i=0;i<12;++i) f.ui.Button("More"); f.End(); };
    f.Frame(); submit(); const float initial=first.y;
    f.Frame(200,200); f.input.mouse.wheelDelta=-120; submit();
    const int x=static_cast<int>(first.x+first.width*.5f),y=static_cast<int>(first.y+first.height*.5f);
    Check(first.y<initial&&y>106&&y<initial,"clip fixture points into covered title without drag/resize flags");
    f.Frame(x,y,true,true); submit();
    Check(f.ui.ActiveId()!=firstId,"scrolled content cannot take press through title clip");
}
void InitialKeyboardOwner() {
    Fixture f; UIId a=0,b=0,c=0;
    auto submit=[&]() { f.Window(); f.ui.Button("A"); a=f.ui.LastItemId(); f.ui.BeginChild("Nested",Vec2(160,100)); f.ui.Button("B"); b=f.ui.LastItemId(); f.ui.EndChild(); f.ui.Button("C"); c=f.ui.LastItemId(); f.End(); };
    auto next=[&]() { f.input=UIInputState{}; f.input.pressedNavigationKeys={UINavigationKey::Next}; f.ui.Begin(.016f); submit(); };
    f.Frame(); submit(); next(); Check(f.ui.FocusedId()==a,"keyboard-only navigation acquires first window item");
    next(); Check(f.ui.FocusedId()==b,"keyboard-only focus adopts window owner and visits nested child");
    next(); Check(f.ui.FocusedId()==c,"keyboard-only focus returns from child to window body");
}
void ConditionalPersistence() {
    std::filesystem::remove("conditional.json");
    auto submitA=[](Fixture& f) { f.ui.BeginWindow("Conditional A",Rect2D(100,100,300,250),UIWindow_Movable); f.ui.EndWindow(); };
    auto submitB=[](Fixture& f,unsigned flags=UIWindow_Movable) { f.ui.BeginWindow("Conditional B",Rect2D(500,100,300,250),flags); f.ui.EndWindow(); };
    { Fixture f; f.ui.SetLayoutPath("conditional.json"); f.Frame(); f.ui.SetNextWindowRect(Rect2D(20,30,320,240)); submitA(f); f.ui.SetNextWindowRect(Rect2D(520,40,330,260)); submitB(f); f.ui.End(); f.ui.FlushLayout(); }
    { Fixture f; f.ui.SetLayoutPath("conditional.json"); f.Frame(); submitA(f); f.ui.End(); f.ui.FlushLayout(); }
    { Fixture f; f.ui.SetLayoutPath("conditional.json"); f.Frame(); submitB(f); f.ui.End(); const auto r=f.ui.WindowRect("Conditional B"); Check(Near(r.x,520)&&Near(r.y,40)&&Near(r.width,330),"save retains loaded conditional windows not submitted this run"); }
    { Fixture f; f.ui.SetLayoutPath("conditional.json"); f.Frame(); submitA(f); submitB(f,UIWindow_Movable|UIWindow_NoSavedLayout); f.ui.End(); f.ui.FlushLayout(); }
    { Fixture f; f.ui.SetLayoutPath("conditional.json"); f.Frame(); submitB(f); f.ui.End(); Check(Near(f.ui.WindowRect("Conditional B").x,500),"explicit NoSavedLayout removes previously loaded saved entry"); }
}
void LegacyOverrides() {
    Fixture f; f.Frame(); f.Window(0); f.ui.Button("Legacy"); const auto original=f.ui.LastItemRect(); f.End();
    f.Frame(); f.ui.SetNextWindowRect(Rect2D(20,30,320,240)); f.ui.SetNextWindowMinSize(Vec2(1000,1000)); f.Window(0); f.ui.Button("Legacy"); const auto overridden=f.ui.LastItemRect(); f.End();
    Check(Near(overridden.x-original.x,-80)&&Near(overridden.y-original.y,-70),"explicit rect override applies to flags zero window");
    f.Frame(); f.Window(0); f.ui.Button("Legacy"); const auto restored=f.ui.LastItemRect(); f.End();
    Check(Near(restored.x,original.x)&&Near(restored.y,original.y),"flags zero rect override is consumed after one call");
    f.Frame(); f.ui.SetNextWindowRect(Rect2D(std::numeric_limits<float>::infinity(),0,20,20)); f.Window(0); f.ui.Button("Legacy"); const auto finite=f.ui.LastItemRect(); f.End();
    Check(Near(finite.x,original.x)&&Near(finite.y,original.y),"flags zero ignores nonfinite explicit override");
}
void DocumentCanvas() {
    Fixture f; f.ui.SetCanvasSize(Vec2(800,600));
    f.Frame(); f.ui.SetNextWindowRect(Rect2D(0,0,1500,900)); f.Window(); f.End();
    Check(f.ui.WindowRect("Window").width<=800 && f.ui.WindowRect("Window").height<=600,"configured canvas clamps window dimensions");
    f.Frame(); f.Window(); f.ui.SetNextItemRect(Rect2D(210,220,140,45)); f.ui.Button("Placed"); auto r=f.ui.LastItemRect(); f.End();
    Check(Near(r.x,210)&&Near(r.y,220)&&Near(r.width,140)&&Near(r.height,45),"explicit widget rectangle uses document geometry");
    Fixture drag; drag.Frame(); drag.Window(); drag.End();
    drag.Frame(200,115,true,true); drag.Window(); drag.End();
    drag.ui.CancelWindowInteraction("Window");
    drag.Frame(260,160,false,true); drag.Window(UIWindow_Resizable|UIWindow_NoSavedLayout); drag.End();
    Check(Near(drag.ui.WindowRect("Window").x,100),"cancel window interaction stops in-flight movement");
}
void CanvasFromHost() {
    // A modal popup centres on the configured canvas, not on a fixed 1920x1080.
    {
        Fixture f; f.ui.SetCanvasSize(Vec2(1280,720));
        const auto popup=f.ui.GetId("CanvasPopup");
        auto submit=[&](bool open) {
            f.Frame();
            if(open) f.ui.OpenPopup(popup);
            if(f.ui.BeginPopupModal(popup,"Canvas")) { f.ui.Label("Modal body"); f.ui.EndPopup(); }
            f.ui.End();
        };
        submit(true); submit(false);
        Rect2D box; bool found=false;
        for(const auto& c:f.ui.DrawList().Commands()) if(c.type==UIDrawCommandType::Rect&&c.rect.layer==UIDrawLayer::PanelBack) { box=c.rect.rect; found=true; }
        Check(found,"modal popup panel is emitted");
        Check(found&&Near(box.x+box.width*.5f,640)&&Near(box.y+box.height*.5f,360),"modal popup is centred on the 1280x720 canvas");
        Check(found&&box.x>=0&&box.y>=0&&box.x+box.width<=1280.1f&&box.y+box.height<=720.1f,"modal popup lies inside the 1280x720 canvas");
    }
    // The style editor window is placed from the canvas the context reports.
    {
        Fixture f; f.ui.SetCanvasSize(Vec2(1280,720));
        UIStyleEditor editor; editor.open=true;
        f.Frame(); editor.Emit(f.ui,UIWindow_NoSavedLayout); f.ui.End();
        const auto r=f.ui.WindowRect("Style editor##ui-style-editor");
        Check(r.width>0&&r.height>0,"style editor window is emitted on a small canvas");
        Check(r.x>=0&&r.y>=0&&r.x+r.width<=1280.1f&&r.y+r.height<=720.1f,"style editor window lies inside the 1280x720 canvas");
    }
    {
        Fixture f;
        UIStyleEditor editor; editor.open=true;
        f.Frame(); editor.Emit(f.ui,UIWindow_NoSavedLayout); f.ui.End();
        const auto r=f.ui.WindowRect("Style editor##ui-style-editor");
        Check(Near(r.x,1010)&&Near(r.y,290)&&Near(r.width,690)&&Near(r.height,690),"style editor window keeps its 1920x1080 rect on the default canvas");
    }
}
// A window squeezed by a small canvas gets its own rectangle back when the canvas grows
// again; one the user moved while the canvas was small keeps the new place.
void CanvasShrinksAndGrows() {
    const auto frame=[](Fixture& f,Vec2 canvas,int x=-100,int y=-100,bool press=false,bool down=false,bool release=false) {
        f.ui.SetCanvasSize(canvas); f.Frame(x,y,press,down,release);
        f.ui.BeginWindow("Squeezed",Rect2D(500,100,400,300),flags); f.ui.EndWindow(); f.ui.End();
        return f.ui.WindowRect("Squeezed");
    };
    Fixture f;
    auto r=frame(f,Vec2(1280,720));
    Check(Near(r.x,500)&&Near(r.y,100)&&Near(r.width,400)&&Near(r.height,300),"window starts at its own rectangle");
    frame(f,Vec2(320,180)); r=frame(f,Vec2(320,180));
    Check(r.width<=320.1f&&r.height<=180.1f&&r.x<=320.f-64.f+.1f,"a small canvas squeezes the window");
    r=frame(f,Vec2(1280,720));
    Check(Near(r.x,500)&&Near(r.y,100)&&Near(r.width,400)&&Near(r.height,300),"the window gets its rectangle back when the canvas grows");
    frame(f,Vec2(1280,720),700,110,true,true); frame(f,Vec2(1280,720),650,130,false,true); frame(f,Vec2(1280,720),650,130,false,false,true);
    frame(f,Vec2(320,180)); r=frame(f,Vec2(1280,720));
    Check(Near(r.x,450)&&Near(r.y,120),"a window the user moved comes back where the user put it");
}
}
int main(int argc,char** argv) {
    winfont::SetDefaultBackend(new TestFontBackend());
    if(argc!=2||!Font_Init(Font_GetDefaultHandle(),18,argv[1])) return 2;
    g_uiFonts.ui=Font_GetDefaultHandle();
    Movement(); Resize(); CollapseAndSize(); Cursors(); Stacking(); Persistence(); ScrollPopupAndLegacy(); AdditionalPersistence(); Robustness(); FocusTransfer(); Clipping(); InitialKeyboardOwner(); ConditionalPersistence(); LegacyOverrides();
    DocumentCanvas();
    CanvasFromHost();
    CanvasShrinksAndGrows();
    std::printf("Window tests: %d checks, %d failures\n",checks,failures); return failures?1:0;
}
