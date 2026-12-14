// SPDX-License-Identifier: MIT
#include "ui_document_runtime.h"
#include "ui_document_style.h"
#include "ui_context.h"
#include "ui_input.h"
#include "ui_widgets.h"
#include "ui_atlas_cache.h"
#include "winfont_textbox.h"
#include <set>
namespace UIDocument {
MeasureText FontMeasure(UIFontSet& fonts) {
    return [&fonts](const std::string& text,const TextProperties& p) {
        auto font=fonts.ui;
        if(p.font=="title"&&fonts.title)font=fonts.title;if(p.font=="debug"&&fonts.debug)font=fonts.debug;
        float width=Font_MeasureTextWidthScaled(font,text.c_str(),p.scale),height=Font_MeasureTextHeightScaled(font,text.c_str(),p.scale);if(p.wrap&&p.wrapWidth>0){width=std::min(width,p.wrapWidth);height=Font_MeasureWrappedHeightScaled(font,text.c_str(),p.wrapWidth,p.scale);}return Vec2(width,height);
    };
}
struct Runtime::Impl {
    struct Window { bool visible=false, initialized=false, movable=false; unsigned flags=0; Rect2D rect; std::string label; };
    std::unique_ptr<UIContext> ui{new UIContext};
    UIInputState input;
    UITheme colors;
    UIFontSet fonts;
    std::map<std::string,Window> windows;
    std::map<std::string,Value> locals;
    std::map<std::string,Rect2D> items;
    std::string designSelection;
    bool interactive=true;
    std::set<std::string> raise;
    std::vector<std::string> pending;
    UIDrawList draw;
    Diagnostics errors;
    std::string modal;
    bool menuBar = false;
    ThemeCache* themes = nullptr; // valid only inside Frame
    Value& Bound(const Node& n,Host& host) {
        if(n.binding.empty())return locals.try_emplace(n.id,n.value).first->second;
        auto it=host.values.find(n.binding);
        if(it==host.values.end()||it->second.index()!=n.value.index()) {
            errors.push_back({n.id,"binding","Missing binding or value type mismatch: "+n.binding});
            return locals.try_emplace(n.id,n.value).first->second;
        }
        return it->second;
    }
    void Activate(const Node& n) {
        if(!n.target.empty()) { auto i=windows.find(n.target);if(i!=windows.end()){i->second.visible=true;raise.insert(n.target);} }
        if(!n.action.empty())pending.push_back(n.action);
    }
    void Emit(const Document& doc,const Node& n,const ResolvedTree& tree,Host& host,bool enabled=true) {
        auto* resolved=tree.Find(n.id);if(!resolved||!n.visible)return;
        if(!n.visibilityBinding.empty()){auto i=host.values.find(n.visibilityBinding);if(i!=host.values.end()&&std::holds_alternative<bool>(i->second)&&!std::get<bool>(i->second))return;}
        auto& c=*ui; auto previous=g_screenTheme;auto previousColors=colors;
        g_screenTheme=themes->Get(&n);colors=g_screenTheme.colors;
        // Restored on exit so siblings and parent chrome keep the parent's state.
        const bool parentInteraction=c.InteractionEnabled();
        enabled=enabled&&n.enabled;c.SetInteractionEnabled(enabled);
        if(!enabled){colors.button.colors.normalFill=colors.button.colors.disabledFill;colors.button.colors.normalText=colors.disabledText;colors.bodyText=colors.disabledText;}
        c.PushId(n.id.c_str());
        const size_t first=c.DrawList().Size();auto oldFont=fonts.ui;
        if(n.textRole=="title"&&fonts.title)fonts.ui=fonts.title;if(n.textRole=="debug"&&fonts.debug)fonts.ui=fonts.debug;
        const std::string label=n.label+"##"+n.id;
        const auto& r=resolved->rect;
        auto rectangle=[&]{c.SetNextItemRect(r);};
        if(n.kind=="menubar") {
            menuBar=true;c.BeginMenuBar();for(auto& child:n.children)Emit(doc,child,tree,host,enabled);c.EndMenuBar();menuBar=false;
        } else if(n.kind=="menu") {
            // Menu rows use the context popup's own content measurement.
            bool top=menuBar;if(top)rectangle();
            bool open=c.BeginMenu(label.c_str());items[n.id]=c.LastItemRect();
            if(open) {menuBar=false;for(auto& child:n.children)Emit(doc,child,tree,host,enabled);c.EndMenu();menuBar=top;}
        } else if(n.kind=="command") {if(c.MenuItem(label.c_str(),n.shortcut.c_str()))Activate(n);}
        else if(n.kind=="toggle") {
            auto& v=Bound(n,host);if(auto* checked=std::get_if<bool>(&v)) {
                // "###" keeps the item ID stable while the check prefix flips.
                auto text=std::string(*checked?"[x] ":"[ ] ")+n.label+"###"+n.id;
                if(c.MenuItem(text.c_str(),n.shortcut.c_str())){*checked=!*checked;Activate(n);}
            }
        } else if(n.kind=="menu-radio") {
            auto& v=Bound(n,host);std::string option=n.options.empty()?n.id:n.options[0].value;
            if(auto* selected=std::get_if<std::string>(&v))if(c.MenuRadioItem(label.c_str(),n.shortcut.c_str(),*selected==option)){*selected=option;Activate(n);}
        } else if(n.kind=="menu-separator")c.Separator();
        else if(n.kind=="button") {rectangle();if(c.Button(label.c_str()))Activate(n);}
        else if(n.kind=="checkbox") {rectangle();auto& v=Bound(n,host);if(auto* b=std::get_if<bool>(&v))if(c.Checkbox(label.c_str(),*b))Activate(n);}
        else if(n.kind=="radio") {rectangle();auto& v=Bound(n,host);if(auto* s=std::get_if<std::string>(&v)){auto option=n.options.empty()?n.id:n.options[0].value;int selected=*s==option?1:0;if(c.RadioButton(label.c_str(),selected,1)){*s=option;Activate(n);}}}
        else if(n.kind=="slider") {rectangle();auto& v=Bound(n,host);if(auto* f=std::get_if<float>(&v))if(c.SliderFloat(label.c_str(),*f,n.minimum,n.maximum))Activate(n);}
        else if(n.kind=="dropdown") {
            rectangle();auto& v=Bound(n,host);auto options=n.options;
            if(!n.optionSource.empty()) {auto i=host.options.find(n.optionSource);if(i!=host.options.end())options=i->second;else errors.push_back({n.id,"optionSource","Unknown option source"});}
            if(auto* s=std::get_if<std::string>(&v)) {
                int index=-1;std::vector<std::string> labels;
                for(size_t i=0;i<options.size();++i){labels.push_back(options[i].label);if(options[i].value==*s)index=int(i);}
                if(c.Combo(label.c_str(),index,labels)&&index>=0&&index<int(options.size())){*s=options[index].value;Activate(n);}
            }
        } else if(n.kind=="label") {c.ReportItemRect(r);auto style=UIHelpers_MakeTextStyle(UITextRole::Body,colors.bodyText,n.textAlign=="center"?UITextAlign::Center:n.textAlign=="right"?UITextAlign::Right:UITextAlign::Left,UITextVAlign::Middle,colors.textScale,UI_TEXT_CLIP|(n.wrap?UI_TEXT_WRAP:0));c.DrawList().AddText(r,n.label,style);}
        else if(n.kind=="separator") {rectangle();c.Separator();}
        else if(n.kind=="image") {
            c.ReportItemRect(r);
            UIAtlasRegion region;
            if(UIAtlas_FindRegion(n.atlas,n.region,region))c.DrawList().AddSpriteRect(r,region.texture,region.uv);
            else {c.DrawList().AddBorder(r,SRGBHex(0xFF6688));errors.push_back({n.id,"region","Missing image region"});}
        } else if(n.kind=="tabs") {
            auto strip=r;strip.height=36; c.SetNextItemRect(strip);
            if(!interactive){const Node* chosen=n.children.empty()?nullptr:&n.children[0];for(auto& tab:n.children)if(Find(tab,designSelection))chosen=&tab;if(chosen)c.SelectTab(n.id.c_str(),(chosen->label+"##"+chosen->id).c_str());}
            if(c.BeginTabBar(n.id.c_str())) {
                for(auto& tab:n.children) {
                    const auto headStart=c.DrawList().Size();
                    const bool open=c.BeginTabItem((tab.label+"##"+tab.id).c_str());
                    // Menu roles use legacy renderer colors; authored roles keep
                    // the explicit document text color, including selected tabs.
                    for(size_t i=headStart;i<c.DrawList().Size();++i){auto& command=c.DrawList().CommandsMutable()[i];if(command.type==UIDrawCommandType::Text)command.text.style.role=n.textRole=="title"?UITextRole::Title:n.textRole=="debug"?UITextRole::Debug:UITextRole::Body;}
                    if(open){if(auto* page=tree.Find(tab.id))c.BeginRegion(page->rect);for(auto& child:tab.children)Emit(doc,child,tree,host,enabled);if(tree.Find(tab.id))c.EndRegion();c.EndTabItem();}
                }
                c.EndTabBar();
            }
        } else {
            if(n.kind=="panel") {
                if(!UIChrome_TryDrawSkinned(c.DrawList(),r,g_screenTheme.panelSkin,UIVisualState::Normal,UIDrawLayer::PanelBack)) {
                    c.DrawList().AddRect(r,colors.panel.colors.normalFill,UIDrawLayer::PanelBack);c.DrawList().AddBorder(r,colors.panel.colors.normalBorder,colors.panel.borderThickness,UIDrawLayer::PanelChrome);
                }
            }
            if(n.scrollable){
                rectangle();c.BeginChild("##document-scroll",Vec2(r.width,r.height));float scroll=c.CurrentScrollY();
                auto shifted=tree;
                std::function<void(ResolvedNode&,bool)> shift=[&](ResolvedNode& item,bool active){bool descendants=active||item.id==n.id;if(active)item.rect.y-=scroll;for(auto& child:item.children)shift(child,descendants);};shift(shifted.root,false);
                for(auto& child:n.children)Emit(doc,child,shifted,host,enabled);c.EndChild();
            }else{c.BeginRegion(r);for(auto& child:n.children)Emit(doc,child,tree,host,enabled);c.EndRegion();}
        }
        if(n.children.empty()){items[n.id]=c.LastItemRect();for(size_t i=first;i<c.DrawList().Size();++i){auto& command=c.DrawList().CommandsMutable()[i];if(command.type==UIDrawCommandType::Text)command.text.style.role=n.textRole=="title"?UITextRole::Title:n.textRole=="debug"?UITextRole::Debug:UITextRole::Body;}}
        fonts.ui=oldFont;c.PopId();g_screenTheme=previous;colors=previousColors;c.SetInteractionEnabled(parentInteraction);
    }
};
Runtime::Runtime():impl_(new Impl){}
Runtime::~Runtime()=default;
void Runtime::Reset(const Document& d) {
    impl_.reset(new Impl);
    for(auto& n:d.root.children)if(n.kind=="window") {auto& w=impl_->windows[n.id];w.visible=n.visible;w.label=n.label+"##"+n.id;w.movable=n.movable;}
}
void Runtime::Frame(const Document& doc,Host& host,const ResolvedTree& geometry,UIInputState& input,UIFontSet& fonts,float dt,bool interactive) {
    auto& p=*impl_;auto& c=*p.ui;p.errors.clear();p.pending.clear();p.items.clear();p.interactive=interactive;p.input=input;
    if(!interactive)p.input.inputConsumed=true;
    ThemeCache themes(doc);p.themes=&themes;
    auto previous=g_screenTheme;const auto& screen=themes.Get();g_screenTheme=screen;p.colors=screen.colors;
    p.fonts=fonts;c.Bind(p.input,p.colors,p.fonts);c.SetActionNavigation(false);c.SetCanvasSize(doc.canvas);c.SetInspector(nullptr);
    // Cancel captures before Begin, which processes window dragging.
    for(auto& n:doc.root.children) {
        auto i=p.windows.find(n.id);if(i==p.windows.end()) {auto& w=p.windows[n.id];w.visible=n.visible;w.label=n.label+"##"+n.id;}
        auto& w=p.windows[n.id];
        unsigned flags=UIWindow_NoSavedLayout|(n.movable?UIWindow_Movable:0)|(n.resizable?UIWindow_Resizable:0)|(n.collapsible?UIWindow_Collapsible:0)|(!n.titleBar?UIWindow_NoTitleBar:0)|(n.closeButton?UIWindow_CloseButton:0);
        if(w.initialized&&w.flags!=flags)c.CancelWindowInteraction(w.label.c_str());w.flags=flags;
    }
    p.modal.clear();for(auto& n:doc.root.children)if(n.modal&&p.windows[n.id].visible)p.modal=n.id;
    c.SetModalWindow(p.modal.empty()?nullptr:p.windows[p.modal].label.c_str());
    c.Begin(dt);
    for(auto& id:p.raise)if(p.windows.count(id))c.RaiseWindow(p.windows[id].label.c_str());p.raise.clear();
    for(auto& n:doc.root.children) {
        auto& w=p.windows[n.id];if(!w.visible&&(interactive||!Find(n,p.designSelection)))continue;
        auto* authored=geometry.Find(n.id);if(!authored)continue;
        bool modal=n.id==p.modal;
        const auto& theme=themes.Get(&n);p.colors=theme.colors;g_screenTheme=theme;
        p.colors.panel.innerPadding=UIEdgeSizes(n.padding);
        if(!interactive||!w.initialized||!n.movable){auto rect=authored->rect;if(interactive&&w.initialized){auto current=c.WindowRect(w.label.c_str());rect.width=current.width;rect.height=current.height;}c.SetNextWindowRect(rect);}
        c.SetNextWindowMinSize(Vec2(std::max(64.f,n.minWidth),std::max(64.f,n.minHeight)));
        c.SetInteractionEnabled(n.enabled&&(p.modal.empty()||modal));
        bool open=c.BeginWindow(w.label.c_str(),authored->rect,w.flags);w.initialized=true;w.rect=c.CurrentWindowRect();
        if(open) {
            // Header fields plus this window only; copying the whole document per window is wasted work.
            Document positioned;positioned.version=doc.version;positioned.canvas=doc.canvas;positioned.theme=doc.theme;positioned.style=doc.style;positioned.root.style=doc.root.style;
            positioned.root.children={n};auto& local=positioned.root.children[0];local.x=w.rect.x;local.y=w.rect.y;local.width=w.rect.width;local.height=w.rect.height;local.anchorX=local.anchorY="start";local.sizing="fixed";
            auto tree=Resolve(positioned,doc.canvas,FontMeasure(fonts));
            float scroll=c.CurrentScrollY();if(scroll!=0){std::function<void(ResolvedNode&,bool)> shift=[&](ResolvedNode& item,bool active){bool descendants=active||item.id==n.id;if(active)item.rect.y-=scroll;for(auto& child:item.children)shift(child,descendants);};shift(tree.root,false);}
            for(auto& child:n.children)p.Emit(doc,child,tree,host,n.enabled&&(p.modal.empty()||modal));
            if(n.closeButton&&n.titleBar) {c.EndChild();c.SetNextItemRect(Rect2D(w.rect.x+w.rect.width-30,w.rect.y+4,26,26));if(c.Button(("x##close"+n.id).c_str()))w.visible=false;}
        }
        c.EndWindow();
    }
    c.SetInteractionEnabled(true);c.End();p.draw=c.DrawList();g_screenTheme=previous;p.themes=nullptr;
    auto pending=std::move(p.pending);
    for(const auto& name:pending) {auto i=host.actions.find(name);if(i!=host.actions.end()){auto callback=i->second;callback();}else impl_->errors.push_back({"","action","Unknown action: "+name});}
}
const UIDrawList& Runtime::DrawList() const {return impl_->draw;}
const Diagnostics& Runtime::Errors() const{return impl_->errors;}
bool Runtime::OpenWindow(const std::string& id){auto i=impl_->windows.find(id);if(i==impl_->windows.end())return false;i->second.visible=true;impl_->raise.insert(id);return true;}
void Runtime::CloseWindow(const std::string& id){auto i=impl_->windows.find(id);if(i!=impl_->windows.end())i->second.visible=false;}
Rect2D Runtime::WindowRect(const std::string& id)const{auto i=impl_->windows.find(id);return i==impl_->windows.end()?Rect2D{}:i->second.rect;}
Rect2D Runtime::ItemRect(const std::string& id)const{auto i=impl_->items.find(id);return i==impl_->items.end()?Rect2D{}:i->second;}
bool Runtime::IsWindowOpen(const std::string& id)const{auto i=impl_->windows.find(id);return i!=impl_->windows.end()&&i->second.visible;}
void Runtime::SetDesignSelection(const std::string& id){impl_->designSelection=id;}
}
