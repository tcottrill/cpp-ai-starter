// SPDX-License-Identifier: MIT
#define main existing_windows_main
#include "ui_context_windows_test.cpp"
#undef main
#include "ui_document_runtime.h"
#include "ui_document_style.h"
#include "ui_document_view.h"
ScreenTheme MakeScreenThemeByName(const std::string&) { ScreenTheme t;t.colors=MakeDefaultUITheme();return t; }
using namespace UIDocument;
int main(int argc,char** argv) {
    winfont::SetDefaultBackend(new TestFontBackend());
    if(argc!=2||!Font_Init(Font_GetDefaultHandle(),18,argv[1]))return 2;
    g_uiFonts.ui=Font_GetDefaultHandle();
    CanvasView view;view.origin=Vec2(100,50);view.scale=.5f;view.viewport=Rect2D(100,50,500,400);
    auto p=view.ToDocument(Vec2(150,100));Check(Near(p.x,100)&&Near(p.y,100),"zoom maps pointer into document");
    UIDrawList source,target;source.AddRect(Rect2D(20,30,40,50),Vec4(1,1,1,1));view.Append(source,target);
    Check(target.Size()>=3,"view wraps transformed commands in viewport clip");
    Document d;Node window;window.id="main";window.kind="window";window.label="Main";window.x=100;window.y=100;window.width=500;window.height=400;window.titleBar=false;
    Node button;button.id="apply";button.kind="button";button.label="Apply";button.action="apply";button.x=20;button.y=50;button.width=100;button.height=40;
    window.children={button};d.root.children={window};
    Runtime runtime;runtime.Reset(d);Host host;int applied=0;host.actions["apply"]=[&]{++applied;};
    auto measure=[](const std::string& s,const TextProperties&){return Vec2(float(s.size())*9,18.f);};auto tree=Resolve(d,d.canvas,measure);
    auto frame=[&](int x,int y,bool press,bool down,bool release,bool interactive=true){UIInputState input;input.mouse.pos={x,y};input.mouse.leftPressed=press;input.mouse.leftDown=down;input.mouse.leftReleased=release;runtime.Frame(d,host,tree,input,g_uiFonts,.016f,interactive);};
    frame(0,0,false,false,false);frame(140,170,true,true,false);frame(140,170,false,false,true);
    if(applied!=1) {
        std::printf("action count %d, window %.0f %.0f\n",applied,runtime.WindowRect("main").x,runtime.WindowRect("main").y);
        for(auto& command:runtime.DrawList().Commands())if(command.type==UIDrawCommandType::Text)std::printf("text %s rect %.0f %.0f %.0f %.0f\n",command.text.text.c_str(),command.text.rect.x,command.text.rect.y,command.text.rect.width,command.text.rect.height);
        for(auto& e:runtime.Errors())std::printf("runtime error %s\n",e.message.c_str());
    }
    Check(applied==1,"runtime button invokes named host action once");
    frame(140,170,true,true,false,false);frame(140,170,false,false,true,false);Check(applied==1,"design mode blocks runtime actions");
    Check(runtime.OpenWindow("main")&&!runtime.OpenWindow("missing"),"window targets validate and existing instance opens");
    auto original=Serialize(d);frame(200,115,true,true,false);frame(250,160,false,true,false);Check(Serialize(d)==original,"runtime interactions never mutate authored defaults");
    Node about=window;about.id="about";about.label="About";about.x=700;about.modal=true;about.visible=false;about.children={button};about.children[0].id="aboutAction";about.children[0].action="about";d.root.children.push_back(about);runtime.Reset(d);tree=Resolve(d,d.canvas,measure);
    frame(0,0,false,false,false);runtime.OpenWindow("about");frame(0,0,false,false,false);
    int before=applied;frame(140,170,true,true,false);frame(140,170,false,false,true);
    Check(applied==before,"modal blocks underlying document controls");
    int aboutCount=0;host.actions["about"]=[&]{++aboutCount;};frame(740,170,true,true,false);frame(740,170,false,false,true);Check(aboutCount==1,"modal controls remain interactive while background is blocked");
    runtime.CloseWindow("about");frame(0,0,false,false,false);frame(140,170,true,true,false);frame(140,170,false,false,true);
    Check(applied==before+1,"closing modal restores underlying interaction");
    d.root.children.resize(1);Node panel;panel.id="clipPanel";panel.kind="panel";panel.width=80;panel.height=80;panel.x=20;panel.y=20;panel.padding=0;Node outside=button;outside.id="outside";outside.x=100;outside.y=0;outside.action="outside";panel.children={outside};d.root.children[0].children={panel};runtime.Reset(d);tree=Resolve(d,d.canvas,measure);int outsideCount=0;host.actions["outside"]=[&]{++outsideCount;};
    auto outsideRect=tree.Find("outside")->rect;frame(0,0,false,false,false);frame(int(outsideRect.x+10),int(outsideRect.y+10),true,true,false);frame(int(outsideRect.x+10),int(outsideRect.y+10),false,false,true);
    Check(outsideCount==0,"nested panel clips input outside its bounds");
    d.root.children[0].children={button};d.root.children[0].titleBar=true;d.root.children[0].closeButton=false;d.root.children[0].resizable=true;runtime.Reset(d);tree=Resolve(d,d.canvas,measure);
    frame(0,0,false,false,false);frame(250,115,true,true,false);frame(290,150,false,true,false);frame(290,150,false,false,true);Check(Near(runtime.WindowRect("main").x,100),"fixed runtime window rejects title drag");
    frame(600,300,true,true,false);frame(650,300,false,true,false);frame(650,300,false,false,true);Check(runtime.WindowRect("main").width>500,"fixed runtime window can resize independently");
    d.root.children[0].movable=true;d.root.children[0].resizable=false;tree=Resolve(d,d.canvas,measure);frame(0,0,false,false,false);frame(250,115,true,true,false);frame(290,150,false,true,false);frame(290,150,false,false,true);Check(Near(runtime.WindowRect("main").x,140),"movable runtime window title drag works");
    Document settings;Diagnostics errors;auto root=std::filesystem::path(__FILE__).parent_path()/"fixtures";Check(Load(root/"data/ui/screens/settings.json",settings,errors),"runtime test loads real Settings template");d=settings;runtime.Reset(d);runtime.SetDesignSelection("master");tree=Resolve(d,d.canvas,measure);frame(0,0,false,false,false,false);
    bool master=false,resolution=false;for(auto& command:runtime.DrawList().Commands())if(command.type==UIDrawCommandType::Text){master=master||command.text.text=="Master volume";resolution=resolution||command.text.text=="Resolution";}
    Check(master&&!resolution,"design selection reveals the selected tab content");
    bool themedTab=false;for(auto& command:runtime.DrawList().Commands())if(command.type==UIDrawCommandType::Text&&command.text.text=="Sound")themedTab=command.text.style.role==UITextRole::Body;
    Check(themedTab,"tab headers retain authored text role so renderer honors theme colors");
    d=Document{};window.titleBar=true;window.closeButton=true;window.movable=true;window.children.clear();d.root.children={window};runtime.Reset(d);tree=Resolve(d,d.canvas,measure);frame(0,0,false,false,false);frame(580,115,true,true,false);frame(580,115,false,false,true);Check(!runtime.IsWindowOpen("main"),"movable title close button closes window instead of dragging it");
    window.closeButton=false;window.movable=true;d.root.children={window};runtime.Reset(d);tree=Resolve(d,d.canvas,measure);frame(0,0,false,false,false,false);d.root.children[0].x=300;d.root.children[0].width=700;tree=Resolve(d,d.canvas,measure);frame(0,0,false,false,false,false);Check(Near(runtime.WindowRect("main").x,300)&&Near(runtime.WindowRect("main").width,700),"design renderer follows authored window geometry during drag");
    panel.scrollable=true;panel.width=240;panel.height=80;Node text; text.id="longLabel";text.kind="label";text.label="Below viewport";text.y=200;text.width=160;text.height=40;panel.children={text};window.children={panel};window.titleBar=false;window.movable=false;d.root.children={window};runtime.Reset(d);tree=Resolve(d,d.canvas,measure);frame(0,0,false,false,false);auto beforeScroll=runtime.ItemRect("longLabel");UIInputState wheel;wheel.mouse.pos={140,140};wheel.mouse.wheelDelta=-1;runtime.Frame(d,host,tree,wheel,g_uiFonts,.016f,true);Check(runtime.ItemRect("longLabel").y<beforeScroll.y,"label-only scroll panel measures and scrolls its content");
    d=settings;d.canvas=Vec2(1280,720);runtime.Reset(d);tree=Resolve(d,d.canvas,FontMeasure(g_uiFonts));frame(0,0,false,false,false,false);auto* expected=tree.Find("resolution");Check(expected&&Near(runtime.ItemRect("resolution").y,expected->rect.y)&&Near(runtime.WindowRect("settings").height,tree.Find("settings")->rect.height),"small-canvas runtime and editor use identical effective geometry");
    {
        // Children restore the parent's interaction state, so a disabled
        // window's title close button stays disabled after its content.
        Document locked;Node w;w.id="locked";w.kind="window";w.label="Locked";w.x=100;w.y=100;w.width=500;w.height=400;w.titleBar=true;w.closeButton=true;w.enabled=false;
        Node note;note.id="note";note.kind="label";note.label="Read only";note.x=20;note.y=20;note.width=160;note.height=30;w.children={note};locked.root.children={w};
        d=locked;runtime.Reset(d);tree=Resolve(d,d.canvas,measure);frame(0,0,false,false,false);frame(580,115,true,true,false);frame(580,115,false,false,true);
        Check(runtime.IsWindowOpen("locked"),"disabled window close button stays disabled after emitting children");
    }
    {
        UIContext ids;UIInputState input;UITheme theme=MakeDefaultUITheme();UIFontSet fonts;ids.Bind(input,theme,fonts);
        Check(ids.GetId("[x] Status###statusToggle")==ids.GetId("[ ] Status###statusToggle")&&ids.GetId("A##one")!=ids.GetId("B##one"),"### keeps an ID stable while visible text changes; ## still hashes the full label");
        Check(UIContext::VisibleLabel("[x] Status###statusToggle")=="[x] Status","### suffix is hidden from visible text");
    }
    std::printf("Document runtime: %d checks, %d failures\n",checks,failures);return failures?1:0;
}
