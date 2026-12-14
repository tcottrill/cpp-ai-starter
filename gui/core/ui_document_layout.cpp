// SPDX-License-Identifier: MIT
#include "ui_document_layout.h"
#include "ui_document_style.h"
#include "ui_box_layout.h"
#include <algorithm>
namespace UIDocument {
namespace {
Rect2D Intersect(const Rect2D& a,const Rect2D& b) { float x=std::max(a.x,b.x),y=std::max(a.y,b.y); return {x,y,std::max(0.f,std::min(a.x+a.width,b.x+b.width)-x),std::max(0.f,std::min(a.y+a.height,b.y+b.height)-y)}; }
bool Inside(const Rect2D& r,Vec2 p) { return p.x>=r.x&&p.y>=r.y&&p.x<r.x+r.width&&p.y<r.y+r.height; }
const ResolvedNode* Lookup(const ResolvedNode& n,const std::string& id) { if(n.id==id)return &n; for(auto& c:n.children)if(auto* p=Lookup(c,id))return p; return nullptr; }
bool MenuKind(const Node& n) { return n.kind=="menubar"||n.kind=="menu"||n.kind=="command"||n.kind=="toggle"||n.kind=="menu-radio"||n.kind=="menu-separator"; }
std::string Mode(const Node& n) { return n.kind=="row" ? "row" : n.kind=="column" ? "column" : n.layout; }
// One Resolve call: themes are resolved once per styled node, not per visit.
struct Pass { const MeasureText& measure; Diagnostics& diagnostics; ThemeCache themes; };
TextProperties Text(const ScreenTheme& theme,const Node& n,float wrapWidth) { TextProperties p; p.scale=theme.colors.textScale;p.font=n.textRole=="body"?"ui":n.textRole;p.role=n.textRole;p.align=n.textAlign;p.wrap=n.wrap;p.wrapWidth=wrapWidth;return p; }
// width is the wrap width for this node's own text; children use their authored width.
Vec2 Measure(Pass& pass,const Node& n,float width)
{
    const auto& measure=pass.measure; const auto& theme=pass.themes.Get(&n);
    auto p=Text(theme,n,width); auto size=measure(n.label,p);auto& chrome=theme.colors.button;
    float rowHeight=std::max(chrome.height,measure("Ag",p).y+chrome.padding.top+chrome.padding.bottom);
    float optionWidth=0;for(const auto& o:n.options) { auto v=measure(o.label,p);optionWidth=std::max(optionWidth,v.x);size.y=std::max(size.y,v.y); }
    if(n.kind=="dropdown"){size.x=(n.label.empty()?0:measure(n.label+": ",p).x)+optionWidth+rowHeight+chrome.padding.left+chrome.padding.right;size.y=rowHeight;}
    if(n.kind=="checkbox"||n.kind=="radio"){size.x+=rowHeight+8;size.y=rowHeight;}
    if(n.kind=="slider"){size.x+=180+theme.colors.layout.itemGap;size.y=rowHeight;}
    if(n.kind=="button"){size.x+=chrome.padding.left+chrome.padding.right;size.y=rowHeight;}
    auto mode=Mode(n);
    float main=0,cross=0; int count=0;
    for(const auto& c:n.children) if(c.visible && !MenuKind(c)) {
        auto v=c.sizing=="fixed"?Vec2(std::max(c.width,c.minWidth),std::max(c.height,c.minHeight)):Measure(pass,c,c.width);
        if(mode=="row") { main+=v.x; cross=std::max(cross,v.y); }
        else if(mode=="column") { main+=v.y; cross=std::max(cross,v.x); }
        ++count;
    }
    if(mode=="row")size=Vec2(main+std::max(0,count-1)*n.gap,cross);
    if(mode=="column")size=Vec2(cross,main+std::max(0,count-1)*n.gap);
    bool container=n.kind=="root"||n.kind=="window"||n.kind=="panel"||n.kind=="row"||n.kind=="column"||n.kind=="tabs"||n.kind=="tab";
    float padding=container?n.padding:0;
    return Vec2(std::max(n.minWidth,size.x+2*padding),std::max(n.minHeight,size.y+2*padding));
}
void Anchor(float origin,float available,float offset,float preferred,const std::string& mode,float& pos,float& size)
{ size=preferred; pos=origin+offset; if(mode=="end")pos=origin+available-preferred-offset; if(mode=="center")pos=origin+(available-preferred)*.5f+offset; if(mode=="stretch")size=std::max(0.f,available-2*offset); }
// top: the document root, laid out free with no padding over the canvas.
ResolvedNode Layout(Pass& pass,const Node& n,Rect2D rect,Rect2D clip,bool top)
{
    const auto& measure=pass.measure;
    ResolvedNode result; result.id=n.id; result.rect=rect; result.clip=Intersect(rect,clip);result.minimum=Measure(pass,n,rect.width);
    const auto& theme=pass.themes.Get(&n);
    const float padding=top?0.f:n.padding;
    float title=n.kind=="window"&&n.titleBar ? theme.colors.panel.titleHeight : n.kind=="tabs" ? 36.f : 0.f;
    Rect2D inner(rect.x+padding,rect.y+padding+title,std::max(0.f,rect.width-2*padding),std::max(0.f,rect.height-2*padding-title));
    result.content=inner;
    auto mode=top?std::string("free"):Mode(n); std::vector<const Node*> children;
    // Hidden root windows still need geometry when a menu opens their instance.
    for(const auto& c:n.children)if(c.visible||n.kind=="root")children.push_back(&c);
    std::vector<Rect2D> solved;
    if(mode!="free" && !children.empty()) {
        bool horizontal=mode=="row";
        UIBoxLayout solver(horizontal?UIBoxOrientation::Horizontal:UIBoxOrientation::Vertical,int(inner.x),int(inner.y),int(inner.width),int(inner.height));
        solver.spacing=int(n.gap);
        int required=std::max(0,int(children.size())-1)*int(n.gap);
        for(auto* c:children) {
            auto spec=UIBoxChildSpec::Flex(c->weight);
            float minimum=horizontal?c->minWidth:c->minHeight;
            if(c->sizing=="fixed")spec=UIBoxChildSpec::Fixed(int(std::max(minimum,horizontal?c->width:c->height)));
            if(c->sizing=="content"){auto size=Measure(pass,*c,c->width);spec=UIBoxChildSpec::Fixed(int(std::max(minimum,horizontal?size.x:size.y)));}
            spec.minSize=int(minimum);
            required+=spec.fixedSize>0?spec.fixedSize:spec.minSize;
            solver.children.push_back(spec);
        }
        if(required>(horizontal?inner.width:inner.height)) { pass.diagnostics.push_back({n.id,"layout","Children exceed container; enable scrolling or enlarge it",true}); if(horizontal)solver.w=required;else solver.h=required; }
        solver.Solve(solved);
    }
    size_t index=0;
    for(auto* c:children) {
        Rect2D r;
        if(mode=="free") {
            Vec2 size(std::max(c->width,c->minWidth),std::max(c->height,c->minHeight));
            if(c->sizing=="content")size=Measure(pass,*c,c->width);
            Anchor(inner.x,inner.width,c->x,size.x,c->anchorX,r.x,r.width); Anchor(inner.y,inner.height,c->y,size.y,c->anchorY,r.y,r.height);
            if(c->sizing=="fill") { r.width=std::max(0.f,inner.width-c->x); r.height=std::max(0.f,inner.height-c->y); }
        } else {
            r=solved[index];
            bool horizontal=mode=="row"; float preferred=horizontal?c->height:c->width;
            if(c->align!="stretch") {
                float& extent=horizontal?r.height:r.width; float& position=horizontal?r.y:r.x;
                float available=extent; extent=std::min(available,preferred);
                if(c->align=="center")position+=(available-extent)*.5f; if(c->align=="end")position+=available-extent;
            }
        }
        ++index;
        if(n.kind=="root"&&c->kind=="window"){
            const auto& t=pass.themes.Get(c);float title=c->titleBar?t.colors.panel.titleHeight:0;
            float titleWidth=c->titleBar?measure(c->label,Text(t,*c,c->width)).x+(c->collapsible?title:12.f)+12.f:0;
            float minW=std::clamp(std::max(c->minWidth,std::max(64.f,titleWidth)+2*c->padding),1.f,rect.width);
            float minH=std::clamp(std::max(c->minHeight,title+2*c->padding+1),1.f,rect.height);
            r.width=std::clamp(r.width,minW,rect.width);r.height=std::clamp(r.height,minH,rect.height);
            r.x=std::clamp(r.x,64.f-r.width,rect.width-64.f);r.y=std::clamp(r.y,0.f,std::max(0.f,rect.height-std::max(24.f,title)));
        }
        result.children.push_back(Layout(pass,*c,r,result.clip,false));
    }
    if(n.children.empty()&&!MenuKind(n)&&n.kind!="image"&&n.kind!="separator"&&n.kind!="root") {
        if(result.minimum.x>rect.width+.5f||result.minimum.y>rect.height+.5f)pass.diagnostics.push_back({n.id,"text","Text or options do not fit; enlarge control or use Fit to text",true});
    }
    return result;
}
const Node* Hit(const Node& n,const ResolvedTree& tree,Vec2 p,const std::string& selected)
{
    // Design mode also draws a startup-hidden window while the selection is inside it.
    if(!n.visible&&!(n.kind=="window"&&Find(n,selected)))return nullptr;
    if(n.kind=="tabs"){
        const Node* tab=n.children.empty()?nullptr:&n.children[0];for(auto& c:n.children)if(Find(c,selected))tab=&c;
        if(tab)if(auto* found=Hit(*tab,tree,p,selected))return found;
    }else for(auto i=n.children.rbegin();i!=n.children.rend();++i)if(auto* found=Hit(*i,tree,p,selected))return found;
    auto* r=tree.Find(n.id);return r&&Inside(r->rect,p)&&Inside(r->clip,p)&&n.kind!="root"?&n:nullptr;
}
}
const ResolvedNode* ResolvedTree::Find(const std::string& id) const { return Lookup(root,id); }
TextProperties TextFor(const Document& d,const Node& n) { return Text(ResolveTheme(d,&n),n,n.width); }
ResolvedTree Resolve(const Document& d,Vec2 canvas,const MeasureText& measure)
{
    ResolvedTree out;
    Pass pass{measure,out.diagnostics,ThemeCache(d)};
    out.root=Layout(pass,d.root,Rect2D(0,0,canvas.x,canvas.y),Rect2D(0,0,canvas.x,canvas.y),true);
    return out;
}
std::string DesignPressTarget(const Document& d,const ResolvedTree& tree,Vec2 point,const std::string& selected,bool onResizeHandle)
{
    if(onResizeHandle&&Find(d.root,selected))return selected;
    auto* hit=Hit(d.root,tree,point,selected);
    return hit?hit->id:std::string();
}
}
