// SPDX-License-Identifier: MIT
#include "ui_document_layout.h"
#include "ui_document_style.h"
#include "ui_style_editor.h"
#include <cmath>
#include <iostream>
// Theme factory tests do not activate the process-wide legacy editor.
UIStyleEditor& UIStyleEditor::Get() { static UIStyleEditor instance; return instance; }
void UIStyleEditor::Activate(const ScreenTheme&,ScreenTheme&,UITheme&) {}
using namespace UIDocument;
int failures=0;
void Check(bool c,const char* s) { if (!c) { ++failures; std::cerr<<"FAIL: "<<s<<'\n'; } }
int main() {
    RegisterAllScreenThemes();
    for(const auto& name:{"windows-light","windows-dark"}) {
        auto preset=MakeScreenThemeByName(name);
        Check(preset.name==name,"Windows starter theme is registered");
        auto luminance=[](Vec4 c){return .2126f*c.x+.7152f*c.y+.0722f*c.z;};
        auto contrast=[&](Vec4 a,Vec4 b){float x=luminance(a),y=luminance(b);return (std::max(x,y)+.05f)/(std::min(x,y)+.05f);};
        Check(contrast(preset.colors.bodyText,preset.colors.panel.colors.normalFill)>=7,"Windows body text has strong contrast");
        for(auto state:{UIVisualState::Normal,UIVisualState::Hovered,UIVisualState::Pressed,UIVisualState::Selected,UIVisualState::Capturing})
            Check(contrast(preset.colors.button.colors.TextFor(state),preset.colors.button.colors.FillFor(state))>=4.5f,"Windows control text remains readable in every state");
        Check(!preset.buttonSkin.enabled&&!preset.panelSkin.enabled&&!preset.tabHeadSkin.enabled,"Windows themes use plain chrome without bitmap skins");
    }
    Document d; d.theme="default";
    Node w; w.id="main"; w.kind="window"; w.x=10; w.y=20; w.width=500; w.height=300; w.padding=10; w.titleBar=false; w.layout="row"; w.gap=10;
    Node a; a.id="a"; a.kind="label"; a.label="Test"; a.width=100; a.height=30;
    Node b=a; b.id="b"; b.sizing="fill";
    w.children={a,b}; d.root.children={w};
    auto measure=[](const std::string& s,const TextProperties& p) { return Vec2(float(s.size())*10*p.scale,20*p.scale); };
    auto tree=Resolve(d,d.canvas,measure);
    Check(tree.Find("a")!=nullptr,"layout resolves child by ID");
    if (!tree.Find("a")) return 1;
    Check(tree.Find("a")->rect.x==20 && tree.Find("a")->rect.width==100,"fixed row child uses padding");
    Check(tree.Find("b")->rect.x==130 && tree.Find("b")->rect.width==370,"fill child gets remaining space after gap");
    d.root.children[0].layout="free"; d.root.children[0].children[0].anchorX="end"; d.root.children[0].children[0].x=15;
    tree=Resolve(d,d.canvas,measure);
    Check(tree.Find("a")->rect.x==385,"free trailing anchor uses right offset");
    d.style["text.scale"]=2.f; d.root.children[0].children[0].width=30;
    tree=Resolve(d,d.canvas,measure);
    Check(!tree.diagnostics.empty(),"text overflow warns at increased scale");
    auto theme=ResolveTheme(d,&d.root.children[0].children[0]);
    Check(theme.colors.textScale==2,"document text scale inherited");
    d.root.children[0].children[0].style["text.scale"]=1.f;
    theme=ResolveTheme(d,&d.root.children[0].children[0]);
    Check(theme.colors.textScale==1,"node overrides document style");
    Check(g_uiTheme.textScale==1,"theme resolve never mutates active theme");
    Diagnostics errors;
    Check(!ApplyStyle(theme,Json{{"not-supported",3}},&errors) && !errors.empty(),"unsupported field rejected");
    errors.clear();
    Check(ApplyStyle(theme,Json{{"button.normalFill",Json::array({.5,.5,.5,1})}},&errors),"sRGB color applied");
    Check(std::abs(theme.colors.button.colors.normalFill.x-.214041f)<.001f,"sRGB converted to linear exactly once");
    d.root.children[0].layout="column"; d.root.children[0].height=80; d.root.children[0].children[0].minHeight=100;
    tree=Resolve(d,d.canvas,measure);
    Check(tree.Find("a")->rect.height>=100,"minimum content does not silently shrink");
    d.root.children[0].children[0].kind="dropdown"; d.root.children[0].children[0].label=""; d.root.children[0].children[0].options={{"s","S"},{"long","A very long unselected option"}};
    tree=Resolve(d,d.canvas,measure);
    Check(tree.Find("a")->minimum.x>=280,"unselected dropdown options measured");
    d.root.children[0].children[0].label="Resolution";d.root.children[0].children[0].options={{"long","1920x1080"}};
    tree=Resolve(d,d.canvas,measure);Check(tree.Find("a")->minimum.x>=260,"dropdown minimum includes label separator option and arrow");
    {
        // Canvas presses: empty space starts no drag; a startup-hidden window
        // drawn for its selected content receives its own clicks.
        Document s;s.theme="default";Node main;main.id="main";main.kind="window";main.x=100;main.y=100;main.width=500;main.height=400;main.titleBar=false;
        Node about=main;about.id="about";about.x=200;about.y=150;about.width=300;about.height=200;about.visible=false;Node ok;ok.id="ok";ok.kind="button";ok.x=20;ok.y=20;ok.width=80;ok.height=30;about.children={ok};
        s.root.children={main,about};auto pressTree=Resolve(s,s.canvas,measure);auto* okRect=pressTree.Find("ok");
        Check(okRect!=nullptr,"hidden window content resolves for design display");
        if(okRect){
            Vec2 onOk(okRect->rect.x+5,okRect->rect.y+5);
            Check(DesignPressTarget(s,pressTree,Vec2(1500,900),"main",false).empty(),"pressing empty canvas does not drag the previous selection");
            Check(DesignPressTarget(s,pressTree,onOk,"about",false)=="ok","hidden window shown for its selection receives canvas clicks");
            Check(DesignPressTarget(s,pressTree,onOk,"ok",false)=="ok","selected control inside hidden window stays clickable");
            Check(DesignPressTarget(s,pressTree,onOk,"main",false)=="main","undisplayed hidden window does not intercept clicks");
            Check(DesignPressTarget(s,pressTree,Vec2(1500,900),"ok",true)=="ok","resize handle press keeps current selection");
        }
    }
    std::cout<<"layout/style: "<<failures<<" failures\n"; return failures?1:0;
}
