// SPDX-License-Identifier: MIT
#include "ui_context_internal.h"
#include "ui_text_input_events.h"
#include "ui_tooltip.h"
#include <algorithm>
#include <cassert>
#include <cstring>

namespace {
UIId Hash(UIId seed, const void* data, size_t size)
{
    const auto* bytes = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < size; ++i) { seed ^= bytes[i]; seed *= 1099511628211ull; }
    return seed ? seed : 1;
}
bool Has(const std::vector<UINavigationKey>& keys, UINavigationKey key)
{ return std::find(keys.begin(), keys.end(), key) != keys.end(); }
bool Inside(const Rect2D& r, float x, float y)
{ return x >= r.x && y >= r.y && x < r.x+r.width && y < r.y+r.height; }
}

UIContext::UIContext() : impl_(new UIContextImpl(*this)) { impl_->inspector = &UIInspector::Get(); }
UIContext::~UIContext() { FlushLayout(); UITextInputEvents::SetFocusedContextId(this, 0); }
void UIContext::Bind(UIInputState& input, UITheme& theme, UIFontSet& fonts)
{ impl_->input=&input; impl_->theme=&theme; impl_->fonts=&fonts; }
void UIContext::SetActionNavigation(bool enabled) { if(impl_->actionNav!=enabled) { impl_->actionNav=enabled; impl_->repeat.Reset(); } }
void UIContext::SetInspector(UIInspector* inspector) { impl_->inspector = inspector; }
UIDrawList& UIContext::DrawList() { return impl_->draw; }
UIId UIContext::GetId(const char* label) const
{
    // "###" hashes only the suffix, so the ID survives visible text changes.
    const char* s = label ? label : "";
    if (const char* stable = std::strstr(s, "###")) s = stable;
    return Hash(impl_->ids.back(), s, std::strlen(s));
}
std::string UIContext::VisibleLabel(const char* label)
{ const std::string s=label ? label : ""; return s.substr(0,s.find("##")); }
void UIContext::PushId(const char* s) { impl_->ids.push_back(GetId(s)); }
void UIContext::PushId(int value) { impl_->ids.push_back(Hash(impl_->ids.back(),&value,sizeof(value))); }
void UIContext::PushId(const void* value) { impl_->ids.push_back(Hash(impl_->ids.back(),&value,sizeof(value))); }
void UIContext::PopId() { assert(impl_->ids.size()>1); if(impl_->ids.size()>1) impl_->ids.pop_back(); }
UIId UIContext::HotId() const { return impl_->hot; }
UIId UIContext::ActiveId() const { return impl_->active; }
UIId UIContext::FocusedId() const { return impl_->focus; }
bool UIContext::HasTextFocus() const {for(const auto& item:impl_->items)if(item.id==impl_->focus&&item.text)return true;return false;}
void UIContext::SetFocus(UIId id)
{
    auto& p = *impl_;
    p.focus = id;
    const auto item = std::find_if(p.previous.begin(), p.previous.end(),
        [id](const UIContextImpl::Item& candidate) { return candidate.id == id; });
    p.focusedWindow = item != p.previous.end() ? item->window : p.currentWindow;
}
void UIContext::SetHeldNavigation(const std::vector<UINavigationKey>& keys) { impl_->held=keys; }
Rect2D UIContext::LastItemRect() const { return impl_->last; }
UIId UIContext::LastItemId() const { return impl_->lastId; }

void UIContext::Begin(float dt)
{
    auto& p=*impl_; assert(p.input && p.theme && p.fonts);
    p.tooltip.BeginFrame();
    ++frame_; p.dt=std::max(0.f,dt); p.draw.Clear(); p.hot=0; p.lastId=0;
    if (p.inspector && p.inspector->Enabled() && !p.inspector->DeferredCapture()) p.inspector->BeginFrame();
    p.consumed=p.input->inputConsumed; p.revealFocus=false; p.nextWindowOpacity=1.f;
    p.lastAskedKeys.swap(p.askedKeys); p.askedKeys.clear();
    p.lastDuplicates=p.duplicates; p.duplicates=0;
    if(frame_%1024==0)
        for(auto it=p.seenIds.begin();it!=p.seenIds.end();) { if(it->second+1<frame_) it=p.seenIds.erase(it); else ++it; }
    p.items.clear(); p.layouts.clear(); p.popupScopes.clear(); p.scope=0;
    p.ids.resize(1); p.menuBar=false;
    p.labelWidths.clear();
    p.disabledScopes.clear(); p.disabledDepth=0; p.tables.clear(); p.submittedId=0; p.windowOpen=nullptr;
    p.nextItemRectSet=false;
    if(p.input->navigationEdgesAvailable) p.nav=p.input->navigationEdges;
    else p.input->GetNavigationKeys(p.nav);
    auto held=p.held;
    for(auto key:p.input->heldNavigationKeys) if(!Has(held,key)) held.push_back(key);
    if(p.actionNav) {
        const UIActionKey actions[]={UIActionKey::Left,UIActionKey::Right,UIActionKey::Up,UIActionKey::Down,
            UIActionKey::Next,UIActionKey::Prev,UIActionKey::Accept,UIActionKey::Back};
        const UINavigationKey keys[]={UINavigationKey::Left,UINavigationKey::Right,UINavigationKey::Up,UINavigationKey::Down,
            UINavigationKey::Next,UINavigationKey::Previous,UINavigationKey::Accept,UINavigationKey::Cancel};
        for(size_t i=0;i<8;++i) {
            // Shift+Tab is its own ui_prev binding; the mapper keeps plain Tab
            // (ui_next) silent while it is held, so no Shift check is needed here.
            const auto key=keys[i];
            if(p.input->ActionDown(actions[i]) && !Has(held,key)) held.push_back(key);
            if(p.input->ActionPressed(actions[i]) && !Has(p.nav,key)) p.nav.push_back(key);
        }
    }
    p.ReleaseShortcutKeys(held);
    p.repeat.Append(p.dt,held,p.nav);
    // Win32's legacy picker mapping calls Backspace "Back". In a focused
    // editor the ordered edit stream owns it; controller ui_back stays Cancel.
    const auto editing=std::find_if(p.previous.begin(),p.previous.end(),[&](const UIContextImpl::Item& i){return i.id==p.focus && i.text;});
    const bool backspace=p.input->WasKeyPressed(0x08) || std::any_of(p.input->textEvents.begin(),p.input->textEvents.end(),
        [](const UITextInputEvents::Event& e){return e.type==UITextInputEvents::EventType::EditKey && e.value==0x08;});
    if(editing!=p.previous.end() && backspace)
        p.nav.erase(std::remove(p.nav.begin(),p.nav.end(),UINavigationKey::Back),p.nav.end());
    if(!p.popups.empty()) {
        const auto& top=p.popups.back();
        const auto& mouse=p.input->mouse;
        if(top.opened<frame_ && (Has(p.nav,UINavigationKey::Cancel) || Has(p.nav,UINavigationKey::Back))) {
            p.CloseFrom(p.popups.size()-1); p.consumed=true; p.nav.clear();
        } else if(top.opened<frame_ && (mouse.anyPressed || mouse.leftPressed || mouse.rightPressed)) {
            // Close every popup above the one under the pointer. A modal stops
            // the walk (it never closes on an outside click). A click that lands
            // in a surviving popup reaches it; any other click is consumed.
            const float mx=(float)mouse.pos.x, my=(float)mouse.pos.y;
            size_t keep=p.popups.size();
            bool landed=false;
            while(keep>0) {
                const auto& q=p.popups[keep-1];
                if(Inside(q.rect,mx,my)) { landed=true; break; }
                if(q.modal) break;
                --keep;
            }
            if(keep<p.popups.size()) p.CloseFrom(keep);
            if(!landed) p.consumed=true;
        }
        p.input->inputConsumed=true;
    }
    p.PrepareWindows();
    if(!p.consumed) p.Navigate();
    if(p.consumed) { p.active=0; p.input->inputConsumed=true; }
}
void UIContext::End()
{
    auto& p=*impl_;
    p.tooltip.EndFrameAndEmit(p.draw, *p.input, *p.theme, p.fonts->ui, int(p.canvasSize.x), int(p.canvasSize.y), p.dt);
    assert(p.layouts.empty() && p.popupScopes.empty() && p.ids.size()==1);
    assert(p.disabledScopes.empty() && p.tables.empty());
    p.SealItem();
    auto found=[&](UIId id){return std::find_if(p.items.begin(),p.items.end(),[&](const UIContextImpl::Item& i){return i.id==id;});};
    const auto focusedItem=found(p.focus);
    if(focusedItem==p.items.end() || focusedItem->skipNav) p.focus=0;
    const auto* focusedWindow = p.FindWindow(p.focusedWindow);
    if (focusedWindow && focusedWindow->submitted != frame_)
        p.focusedWindow = 0;
    if(found(p.active)==p.items.end() || p.input->mouse.leftReleased) p.active=0;
    auto focusItem=found(p.focus);
    UITextInputEvents::SetFocusedContextId(this,focusItem!=p.items.end() && focusItem->text ? p.focus : 0);
    // Conditional windows may disappear with a popup open. Such a branch must
    // not keep owning input after it has stopped submitting its contents.
    for(size_t i=0;i<p.popups.size();++i)
        if(p.popups[i].submitted<frame_ && p.popups[i].opened<frame_) { p.CloseFrom(i); break; }
    p.previous.swap(p.items);
    for(auto it=states_.begin();it!=states_.end();) {
        if(!it->second.persistent && frame_-it->second.touched>=2) it=states_.erase(it); else ++it;
    }
    if (p.layoutDirty)
    {
        p.layoutIdle += p.dt;
        if (p.layoutIdle >= .5f)
            FlushLayout();
    }
    if (p.inspector && p.inspector->Enabled())
    {
        p.inspector->SetContextStats(p.popups.size(), states_.size());
        if (!p.inspector->DeferredCapture())
            p.inspector->CaptureAndEmit(p.draw, *p.input, p.popups.size(), states_.size());
    }
}
bool UIContextImpl::Allowed(bool evenDisabled) const
{
    if(Disabled() && !evenDisabled) return false;
    if(consumed || !interactionEnabled) return false;
    if(modalWindow && currentWindow!=modalWindow && popupScopes.empty())return false;
    if (currentWindow && popupScopes.empty())
    {
        const auto* window = FindWindow(currentWindow);
        if (!window || !window->inputReady || window->collapsed)
            return false;
    }
    if(popups.empty()) return popupScopes.empty();
    return !popupScopes.empty() && popupScopes.back()==popups.back().id && popups.back().opened<owner.frame_;
}
bool UIContextImpl::Hover(const Rect2D& rect, bool evenDisabled) const
{ return Allowed(evenDisabled) && PointerAllowed() && input->IsMouseOver((int)rect.x,(int)rect.y,(int)rect.width,(int)rect.height); }
bool UIContextImpl::Interact(UIId id, const Rect2D& rect, bool text, bool horizontal, bool vertical)
{
    SealItem();
    items.push_back({id,scope,rect,text,horizontal,vertical,currentWindow}); lastId=id; last=rect;
    items.back().skipNav=Disabled();
    if(currentWindow && popupScopes.empty()) if(const auto* w=FindWindow(currentWindow)) if(w->flags&UIWindow_NoInput) items.back().skipNav=true;
    NoteId(id,rect);
    if(revealFocus && focus==id) { revealFocus=false; owner.ScrollToItem(); }
    if(Disabled() && active==id) active=0;   // disabled while it was pressed
    if(focusNext) { focusNext=false; if(!Disabled()) { focus=id; focusedWindow=currentWindow; } }
    if(!Allowed()) return false;
    const bool over=Hover(rect);
    if(over) hot=id;
    if (over && input->mouse.leftPressed)
    {
        active = id;
        focus = id;
        focusedWindow = currentWindow;
    }
    bool clicked=false;
    if(active==id && input->mouse.leftReleased) { clicked=over; active=0; items.back().tapped=over && input->mouse.leftPressed; }
    if(focus==id && Has(nav,UINavigationKey::Accept)) clicked=true;
    return clicked;
}
const UIContextImpl::Item* UIContextImpl::Nearest(const Item& from,UINavigationKey key,const std::vector<UIId>& among) const
{
    const bool vertical=key==UINavigationKey::Up || key==UINavigationKey::Down;
    if(!vertical && key!=UINavigationKey::Left && key!=UINavigationKey::Right) return nullptr;
    const float sign=key==UINavigationKey::Down || key==UINavigationKey::Right ? 1.f : -1.f;
    // Along the direction (a) and across it (c): start and size of a rectangle.
    const auto a0=[&](const Rect2D& r){return vertical ? r.y : r.x;};
    const auto an=[&](const Rect2D& r){return vertical ? r.height : r.width;};
    const auto c0=[&](const Rect2D& r){return vertical ? r.x : r.y;};
    const auto cn=[&](const Rect2D& r){return vertical ? r.width : r.height;};
    const Rect2D& f=from.rect;
    const Item* best=nullptr; float bestScore=0.f;
    for(const auto& item:previous) {
        if(item.id==from.id || item.skipNav || item.rect.width<=0.f || item.rect.height<=0.f) continue;
        if(std::find(among.begin(),among.end(),item.id)==among.end()) continue;
        const Rect2D& r=item.rect;
        const float ahead=sign>0.f ? a0(r)-(a0(f)+an(f)) : a0(f)-(a0(r)+an(r));
        if(ahead<-.5f*std::min(an(r),an(f))) continue;        // not on that side
        const float aside=std::max({0.f,c0(r)-(c0(f)+cn(f)),c0(f)-(c0(r)+cn(r))});
        if(!vertical && aside>0.f) continue;                  // sideways stays in the row
        const float start=std::abs(c0(r)-c0(f));
        const float score=std::max(0.f,ahead)+2.f*aside+.05f*start;
        if(!best || score<bestScore) { best=&item; bestScore=score; }
    }
    return best;
}
void UIContextImpl::Navigate()
{
    UIId navScope=0;
    auto current=std::find_if(previous.begin(),previous.end(),[&](const Item& i){return i.id==focus;});
    if(!popups.empty()) navScope=popups.back().id;
    else if(current!=previous.end()) navScope=current->scope;
    else if(!previous.empty()) navScope=previous.front().scope;
    for(auto key:nav) {
        // The first keyboard focus can acquire a window. Rebuild candidates
        // for each edge so later edges in this same frame include its children.
        std::vector<UIId> candidates;
        for (const auto& i : previous)
        {
            const bool inScope = popups.empty() && focusedWindow ? i.window == focusedWindow : i.scope == navScope;
            if (inScope && !i.skipNav)
                candidates.push_back(i.id);
        }
        if (candidates.empty())
            return;
        int direction=0;
        const bool ownsVertical = current != previous.end() && (current->text || current->vertical);
        if (key == UINavigationKey::Next || (key == UINavigationKey::Down && !ownsVertical))
            direction = 1;
        if (key == UINavigationKey::Previous || (key == UINavigationKey::Up && !ownsVertical))
            direction = -1;
        // Text and numeric controls retain horizontal arrows for editing.
        if(current==previous.end() || (!current->text && !current->horizontal)) {
            if(key==UINavigationKey::Right) direction=1;
            if(key==UINavigationKey::Left) direction=-1;
        }
        if(!direction) continue;
        // An arrow goes to the nearest widget on that side. With none there it goes on in
        // the order the widgets were submitted, as Next and Previous always do.
        if(current!=previous.end())
            if(const Item* nearest=Nearest(*current,key,candidates)) {
                focus=nearest->id; revealFocus=true; focusedWindow=nearest->window;
                current=std::find_if(previous.begin(),previous.end(),[&](const Item& i){return i.id==focus;});
                continue;
            }
        auto it=std::find(candidates.begin(),candidates.end(),focus);
        int index=it==candidates.end() ? (direction>0 ? -1 : 0) : (int)(it-candidates.begin());
        focus=candidates[(index+direction+(int)candidates.size())%candidates.size()];
        revealFocus=true;
        current=std::find_if(previous.begin(),previous.end(),[&](const Item& i){return i.id==focus;});
        if (current != previous.end())
            focusedWindow = current->window;
    }
}

Rect2D UIContextImpl::Allocate(float width,float height)
{
    assert(!layouts.empty()); auto& l=layouts.back();
    if(nextItemRectSet) {
        nextItemRectSet=false; l.nextWidth=0;
        auto r=nextItemRect; l.last=last=r;
        l.rowBottom=std::max(l.rowBottom,r.y+r.height); l.y=l.rowBottom+theme->row.gap;
        l.naturalRight=std::max(l.naturalRight,r.x+r.width);
        return r;
    }
    float right=l.bounds.x+l.bounds.width;
    if(!l.columns.empty()) {
        right=l.bounds.x;
        for(int i=0;i<=l.column;++i) right+=l.columns[i]+(i ? theme->row.columnGap : 0.f);
    }
    // Popups size to the natural widths, before fill widths stretch an item.
    if(width>=0) l.naturalRight=std::max(l.naturalRight,l.x+width);
    if(width<0) width=right-l.x;
    if(l.nextWidth!=0) width=l.nextWidth<0 ? right-l.x : l.nextWidth;
    l.nextWidth=0;
    Rect2D r(l.x,l.y,std::max(0.f,width),std::max(0.f,height));
    l.last=r; l.rowBottom=std::max(l.rowBottom,r.y+r.height);
    l.y=l.rowBottom+theme->row.gap;
    float start=l.bounds.x+l.indent;
    for(int i=0;i<l.column && !l.columns.empty();++i) start+=l.columns[i]+theme->row.columnGap;
    l.x=start;
    last=r; return r;
}
bool UIContext::BeginWindow(const char* id,const Rect2D& initialRect,unsigned flags)
{
    auto& p = *impl_;
    if (flags)
        return p.BeginStatefulWindow(id, initialRect, flags);
    const auto& next = p.nextWindowRect;
    const bool useOverride = p.nextWindowRectSet &&
        std::isfinite(next.x) && std::isfinite(next.y) &&
        std::isfinite(next.width) && std::isfinite(next.height);
    const Rect2D rect = useOverride ? next : initialRect;
    p.nextWindowRectSet = false;
    p.nextWindowMinSet = false;
    PushId(id);
    p.draw.PushStack(UIDrawLayer::Content);
    const size_t inspectStart = p.draw.Size();
    const auto& t=*p.theme;
    if(!UIWindowArt_DrawBody(p.draw,rect,false))
    {
        p.draw.AddRect(rect,t.panel.colors.normalFill,UIDrawLayer::PanelBack);
        p.draw.AddBorder(rect,t.panel.colors.normalBorder,t.panel.borderThickness,UIDrawLayer::PanelChrome);
    }
    UIWindowArt_DrawTitle(p.draw,Rect2D(rect.x,rect.y,rect.width,t.panel.titleHeight),false);
    p.Text(Rect2D(rect.x+12,rect.y+8,rect.width-24,t.panel.titleHeight),VisibleLabel(id));
    UIContextImpl::Layout l;
    const UIEdgeSizes pad=UIWindowArt_Padding(t);
    l.bounds=Rect2D(rect.x+pad.left,rect.y+t.panel.titleHeight+pad.top,
        std::max(0.f,rect.width-pad.left-pad.right),
        std::max(0.f,rect.height-t.panel.titleHeight-pad.top-pad.bottom));
    l.x=l.bounds.x; l.y=l.rowBottom=l.contentTop=l.bounds.y;
    l.previousScope=p.scope; l.id=GetId("scope"); p.scope=l.id;
    l.inspectionWindow = p.ids.back();
    p.InspectChrome(id, p.ids.back(), rect, inspectStart, p.ids.back(), p.scope);
    p.layouts.push_back(l); return true;
}
void UIContext::EndWindow()
{
    auto& p=*impl_; assert(!p.layouts.empty());
    if (p.currentWindow)
    {
        p.EndStatefulWindow();
        return;
    }
    p.scope=p.layouts.back().previousScope; p.layouts.pop_back();
    p.draw.PopStack(); PopId();
}
void UIContext::SameLine(float spacing)
{
    auto& p=*impl_; auto& l=p.layouts.back();
    l.x=l.last.x+l.last.width+(spacing<0 ? p.theme->row.gap : spacing); l.y=l.last.y;
}
void UIContext::Spacing(float pixels)
{ auto& p=*impl_; auto& l=p.layouts.back(); l.y+=pixels<0 ? p.theme->row.gap : pixels; l.rowBottom=l.y; }
void UIContext::Indent(float pixels) { auto& l=impl_->layouts.back(); l.indent+=pixels; l.x+=pixels; }
void UIContext::Unindent(float pixels) { auto& l=impl_->layouts.back(); float d=std::min(l.indent,pixels); l.indent-=d; l.x-=d; }
void UIContext::SetNextItemWidth(float width) { impl_->layouts.back().nextWidth=width; }

void UIContext::PushLabelWidth(float width)
{
    impl_->labelWidths.push_back(std::max(0.f, width));
}

Vec2 UIContext::CalcTextSize(const char* label) const
{
    return impl_->Measure(VisibleLabel(label));
}

void UIContext::PopLabelWidth()
{
    assert(!impl_->labelWidths.empty());
    if (!impl_->labelWidths.empty())
        impl_->labelWidths.pop_back();
}
void UIContext::BeginColumns(int count,const float* widths)
{
    auto& p=*impl_; auto& l=p.layouts.back(); assert(count>0 && l.columns.empty());
    if(count<1) return;
    const float width=std::max(0.f,(l.bounds.width-(count-1)*p.theme->row.columnGap)/count);
    for(int i=0;i<count;++i) l.columns.push_back(widths ? std::max(0.f,widths[i]) : width);
    l.column=0; l.columnsTop=l.y; l.columnsBottom=l.y; l.rowBottom=l.y;
}
void UIContext::NextColumn()
{
    auto& p=*impl_; auto& l=p.layouts.back(); if(l.columns.empty()) return;
    l.columnsBottom=std::max(l.columnsBottom,l.rowBottom);
    l.column=(l.column+1)%(int)l.columns.size();
    l.x=l.bounds.x+l.indent;
    for(int i=0;i<l.column;++i) l.x+=l.columns[i]+p.theme->row.columnGap;
    l.y=l.rowBottom=l.columnsTop;
}
void UIContext::EndColumns()
{
    auto& p=*impl_; auto& l=p.layouts.back();
    l.y=std::max(l.rowBottom,l.columnsBottom)+p.theme->row.gap;
    l.rowBottom=l.y; l.x=l.bounds.x+l.indent; l.columns.clear(); l.column=0;
}
bool UIContext::BeginChild(const char* id,Vec2 size)
{
    auto& p=*impl_; const auto r=p.Allocate(size.x,size.y); PushId(id);
    const UIId childId=GetId("child"); auto& state=GetState<UIContextImpl::Child>(childId);
    p.PrepareMultiSelect(state, r.height);
    const float gutter=p.theme->scrollbar.width+4;
    UIScrollbarLayout sb; sb.trackRect=Rect2D(r.x+r.width-gutter,r.y,gutter,r.height); sb.contentHeight=state.height; sb.viewHeight=r.height;
    const int disabledDepth=p.disabledDepth; p.disabledDepth=0;   // a disabled list still scrolls
    auto input=p.WidgetInput(); p.disabledDepth=disabledDepth; UIScrollbar_HandleInput(state.bar,input,sb,UIScrollbarStyle{},*p.theme,&r,nullptr);
    const size_t inspectStart = p.draw.Size();
    UIScrollbar_Emit(p.draw,state.bar,sb,UIScrollbarStyle{},*p.theme,input);
    if (p.inspector && p.inspector->Enabled())
    {
        const char* label = id && id[0] == '#' && id[1] == '#' ? "Scrollbar" : id;
        p.InspectChrome(label, childId, sb.trackRect, inspectStart, p.currentWindow, childId);
    }
    UIContextImpl::Layout l;
    l.bounds=Rect2D(r.x,r.y,std::max(0.f,r.width-gutter),r.height); l.x=r.x; l.scroll=state.bar.scrollY;
    l.y=l.rowBottom=l.contentTop=r.y-l.scroll; l.child=true; l.id=childId; l.previousScope=p.scope;
    l.clipped=true; l.clipRect=l.bounds;
    p.scope=childId; p.layouts.push_back(l); p.draw.PushClip(l.bounds);
    p.input->hitClips.push_back({(int)l.bounds.x,(int)l.bounds.y,(int)l.bounds.width,(int)l.bounds.height});
    return true;
}
void UIContext::EndChild()
{
    auto& p=*impl_; const auto l=p.layouts.back(); assert(l.child);
    auto& state=GetState<UIContextImpl::Child>(l.id); state.height=std::max(0.f,l.rowBottom-l.contentTop);
    if (state.multi.enabled && !state.multi.clipped)
        state.multi.count = state.multi.submittedCount;
    p.input->hitClips.pop_back(); p.draw.PopClip(); p.scope=l.previousScope; p.layouts.pop_back(); PopId();
}
void UIContext::BeginRegion(const Rect2D& rect){auto& p=*impl_;UIContextImpl::Layout l;l.bounds=rect;l.x=rect.x;l.y=l.rowBottom=l.contentTop=rect.y;l.clipped=true;l.clipRect=rect;p.layouts.push_back(l);p.draw.PushClip(rect);p.input->hitClips.push_back({int(rect.x),int(rect.y),int(rect.width),int(rect.height)});}
void UIContext::EndRegion(){auto& p=*impl_;auto l=p.layouts.back();p.layouts.pop_back();p.draw.PopClip();p.input->hitClips.pop_back();if(!p.layouts.empty()){p.layouts.back().rowBottom=std::max(p.layouts.back().rowBottom,l.rowBottom);p.layouts.back().naturalRight=std::max(p.layouts.back().naturalRight,l.naturalRight);}}
float UIContext::CurrentScrollY() const{return impl_->layouts.empty()?0:impl_->layouts.back().scroll;}
UIContext::ListClipper UIContext::ClipList(int count,float rowHeight)
{
    auto& p=*impl_; auto& l=p.layouts.back();
    if (l.child) {
        auto& state = GetState<UIContextImpl::Child>(l.id);
        state.multi.clipped = true;
        state.multi.count = std::max(0, count);
        state.multi.stride = rowHeight;
        p.RevealMultiSelect(state, l.bounds.height);
        const float delta = l.scroll - state.bar.scrollY;
        l.y += delta;
        l.rowBottom += delta;
        l.contentTop += delta;
        l.scroll = state.bar.scrollY;
    }
    p.listOrigin=l.y;
    if(count<=0 || rowHeight<=0) return {};
    int first=std::clamp((int)std::floor((l.bounds.y-l.y)/rowHeight),0,count);
    int last=std::clamp((int)std::ceil((l.bounds.y+l.bounds.height-l.y)/rowHeight),first,count);
    // With the focus in this list the rows just outside are submitted too, so the keyboard
    // can step onto them; the list then scrolls to the focused one. Two, because the scroll
    // shows one frame later than the step.
    if(l.child && p.focus)
        if(const auto* focused=p.PreviousItem(p.focus)) if(focused->scope==l.id) { first=std::max(0,first-2); last=std::min(count,last+2); }
    l.y+=first*rowHeight; l.rowBottom=l.y; return {first,last};
}
void UIContext::EndList(int count,float rowHeight)
{
    auto& p=*impl_; auto& l=p.layouts.back(); l.y=p.listOrigin+std::max(0,count)*std::max(0.f,rowHeight); l.rowBottom=l.y;
}

UIContextImpl::Popup* UIContextImpl::FindPopup(UIId id)
{ auto it=std::find_if(popups.begin(),popups.end(),[&](const Popup& p){return p.id==id;}); return it==popups.end() ? nullptr : &*it; }
void UIContextImpl::CloseFrom(size_t index)
{
    if(index>=popups.size()) return;
    focus=popups[index].restoreFocus; active=0;
    popups.erase(popups.begin()+index,popups.end());
}
void UIContext::OpenPopup(UIId id)
{
    auto& p=*impl_; if(p.FindPopup(id)) return;
    const UIId parent=p.popupScopes.empty() || !p.FindPopup(p.popupScopes.back()) ? 0 : p.popupScopes.back();
    // Opening a sibling replaces the old branch. Nested branches stay ordered.
    auto sibling=std::find_if(p.popups.begin(),p.popups.end(),[&](const UIContextImpl::Popup& q){return q.parent==parent;});
    if(sibling!=p.popups.end()) p.CloseFrom((size_t)(sibling-p.popups.begin()));
    UIContextImpl::Popup popup; popup.id=id; popup.parent=parent; popup.anchor=p.last; popup.restoreFocus=p.focus;
    popup.opened=frame_; p.Place(popup);
    p.popups.push_back(popup); p.focus=0; p.active=0; p.input->inputConsumed=true;
}
void UIContext::OpenPopupAtPointer(UIId id)
{
    auto& p=*impl_; const Rect2D last=p.last;
    p.last=Rect2D((float)p.input->mouse.pos.x,(float)p.input->mouse.pos.y,0.f,0.f);
    OpenPopup(id);
    p.last=last;
}
// Sizes a popup from its contents as measured by the previous EndPopup (an
// estimate until then) and places it: modals centred, others at their anchor
// (submenus beside it), flipped and clamped onto the canvas.
void UIContextImpl::Place(Popup& popup) const
{
    const float pad=12.f+(popup.modal ? UIWindowArt_Inset() : 0.f), margin=16.f, canvasW=canvasSize.x, canvasH=canvasSize.y;
    const float title=popup.modal ? theme->panel.titleHeight : 0.f;
    float w=popup.measured ? popup.content.x+2*pad : 300.f;
    float h=popup.measured ? popup.content.y+2*pad+title : 260.f;
    const float maxW=std::max(1.f,canvasW-2*margin),maxH=std::max(1.f,canvasH-2*margin);
    w=std::clamp(w,std::min(popup.modal ? 360.f : 120.f,maxW),maxW);
    h=std::clamp(h,std::min(40.f,maxH),maxH);
    Rect2D r(0,0,w,h);
    if(popup.modal) { r.x=(canvasW-w)*.5f; r.y=(canvasH-h)*.5f; }
    else {
        const Rect2D& a=popup.anchor;
        r.x=popup.parent ? a.x+a.width : a.x;
        r.y=popup.parent ? a.y : a.y+a.height;
        if(r.x+w>canvasW) r.x=popup.parent ? a.x-w : canvasW-w;
        if(r.y+h>canvasH) r.y=popup.parent ? a.y+a.height-h : a.y-h;
        r.x=std::clamp(r.x,0.f,canvasW-w);
        r.y=std::clamp(r.y,0.f,canvasH-h);
    }
    popup.rect=r;
}
void UIContextImpl::ReportNaturalRight(float right)
{
    if(!layouts.empty()) layouts.back().naturalRight=std::max(layouts.back().naturalRight,right);
}
bool UIContextImpl::BeginPopup(UIId id,bool modal,const char* title)
{
    auto* popup=FindPopup(id); if(!popup) return false;
    popup->modal=modal; popup->submitted=owner.frame_;
    Place(*popup);
    draw.PushStack(UIDrawLayer::Overlay);
    owner.PushId((const void*)(uintptr_t)id);
    const float pad=12.f+(modal ? UIWindowArt_Inset() : 0.f);
    Layout l; l.bounds=Rect2D(popup->rect.x+pad,popup->rect.y+pad,popup->rect.width-2*pad,popup->rect.height-2*pad);
    // A popup escapes the clips around its anchor (scrolling children, an
    // enclosing popup's panel). Suspend the clipped layouts from the innermost
    // enclosing popup inward -- it already suspended older ones -- innermost
    // first, and restore them on EndPopup.
    l.savedMenuBar=menuBar; menuBar=false;
    l.savedInputClips=input->hitClips; input->hitClips.clear();
    size_t firstAncestor=0;
    for(size_t i=0;i<layouts.size();++i) if(layouts[i].popup) firstAncestor=i;
    for(size_t i=firstAncestor;i<layouts.size();++i) if(layouts[i].clipped) l.suspendedDrawClips.push_back(layouts[i].clipRect);
    for(size_t i=0;i<l.suspendedDrawClips.size();++i) draw.PopClip();
    // The first frame only measures the contents; EndPopup drops its drawing.
    l.drawStart=draw.Size(); l.hidden=!popup->measured;
    if(modal) draw.AddRect(Rect2D(0,0,canvasSize.x,canvasSize.y),theme->overlay.modalDimColor,UIDrawLayer::Background);
    // A modal is a window (windowSkin, windowTitleSkin, always the focused look); a menu, combo list or other popup uses popupSkin.
    if(!(modal ? UIWindowArt_DrawBody(draw,popup->rect,true) : UIWindowArt_DrawPopup(draw,popup->rect)))
    {
        draw.AddRect(popup->rect,UITheme_FloatingFill(*theme),UIDrawLayer::PanelBack);
        draw.AddBorder(popup->rect,theme->panel.colors.normalBorder,theme->panel.borderThickness,UIDrawLayer::PanelChrome);
    }
    if(modal) UIWindowArt_DrawTitle(draw,Rect2D(popup->rect.x,popup->rect.y,popup->rect.width,l.bounds.y-popup->rect.y+theme->panel.titleHeight),true);
    if(modal) { Text(Rect2D(l.bounds.x,l.bounds.y,l.bounds.width,theme->panel.titleHeight),title ? title : ""); l.bounds.y+=theme->panel.titleHeight; l.bounds.height-=theme->panel.titleHeight; }
    // Contents never paint outside the panel (only possible past the canvas cap).
    InspectChrome(title ? title : "Popup", id, popup->rect, l.drawStart, currentWindow, id);
    l.clipped=true; l.clipRect=popup->rect; draw.PushClip(popup->rect);
    l.x=l.bounds.x; l.y=l.rowBottom=l.contentTop=l.bounds.y; l.popup=true; l.id=id; l.previousScope=scope;
    scope=id; layouts.push_back(l); popupScopes.push_back(id); return true;
}
bool UIContext::BeginPopup(UIId id) { return impl_->BeginPopup(id,false,nullptr); }
bool UIContext::BeginPopupModal(UIId id,const char* title) { return impl_->BeginPopup(id,true,title); }
void UIContext::EndPopup()
{
    auto& p=*impl_; assert(!p.popupScopes.empty());
    const auto l=p.layouts.back();
    // Measure for the next frame's size and placement (it may have closed itself).
    if(auto* popup=p.FindPopup(l.id)) {
        popup->content=Vec2(std::max(0.f,l.naturalRight-l.bounds.x),std::max(0.f,l.rowBottom-l.contentTop));
        popup->measured=true;
    }
    p.draw.PopClip();
    if(l.hidden)
    {
        p.draw.Truncate(l.drawStart);
        if (p.inspector && p.inspector->Enabled()) p.inspector->DiscardFrom(l.drawStart, &p.draw);
    }
    p.scope=l.previousScope; p.menuBar=l.savedMenuBar; p.input->hitClips=l.savedInputClips;
    for(const auto& clip:l.suspendedDrawClips) p.draw.PushClip(clip);
    p.layouts.pop_back(); p.popupScopes.pop_back(); p.draw.PopStack(); PopId();
}
bool UIContext::BeginPopupContextItem(const char* id)
{
    const auto popupId=GetId(id); auto& p=*impl_;
    if(p.Allowed() && p.Hover(p.last) && p.input->mouse.rightPressed) OpenPopup(popupId);
    return BeginPopup(popupId);
}
void UIContext::CloseCurrentPopup()
{
    auto& p=*impl_; if(p.popupScopes.empty()) return;
    auto it=std::find_if(p.popups.begin(),p.popups.end(),[&](const UIContextImpl::Popup& q){return q.id==p.popupScopes.back();});
    if(it!=p.popups.end()) p.CloseFrom((size_t)(it-p.popups.begin()));
    p.consumed=true; p.input->inputConsumed=true;
}
bool UIContext::IsPopupOpen(UIId id) const { return impl_->FindPopup(id)!=nullptr; }
size_t UIContext::PopupCount() const { return impl_->popups.size(); }
bool UIContext::BeginMenuBar() { impl_->menuBar=true; impl_->menuBarId=GetId("##menu-bar"); return true; }
void UIContext::EndMenuBar() {
    auto& p=*impl_; p.menuBar=false;
    auto& l=p.layouts.back(); l.x=l.bounds.x+l.indent; l.y=l.rowBottom+p.theme->row.gap;
}
bool UIContext::BeginMenu(const char* label)
{
    auto& p=*impl_; const auto id=GetId(label); bool activate=Button(label);
    p.items.back().horizontal=!p.popupScopes.empty();
    if(p.menuBar) SameLine();
    if(p.Allowed() && !p.popupScopes.empty() && (p.Hover(p.last) || (p.focus==p.lastId && Has(p.nav,UINavigationKey::Right)))) activate=true;
    // With a menu of this bar open, moving over another title opens that one instead.
    const bool topLevel=p.menuBar && p.popupScopes.empty();
    if(topLevel && !p.Disabled() && !p.popups.empty() && p.popups[0].menuBar==p.menuBarId && p.popups[0].id!=id &&
       p.popups[0].opened<frame_ && Inside(p.last,(float)p.input->mouse.pos.x,(float)p.input->mouse.pos.y)) activate=true;
    if(activate) { OpenPopup(id); if(topLevel) if(auto* popup=p.FindPopup(id)) popup->menuBar=p.menuBarId; }
    return BeginPopup(id);
}
bool UIContext::BeginMenu(const char* label,bool enabled)
{
    if(enabled) return BeginMenu(label);
    BeginDisabled(); Button(label); EndDisabled();
    if(impl_->menuBar) SameLine();
    return false;
}
bool UIContext::BeginMainMenuBar()
{
    auto& p=*impl_; assert(p.layouts.empty());
    const auto& t=*p.theme;
    const float height=std::max(t.button.height,p.Measure("Ag").y+t.button.padding.top+t.button.padding.bottom)+8.f;
    PushId("##main-menu-bar");
    // Above every window (they are in the Content level), below popups and modals (Overlay).
    p.draw.PushStack(UIDrawLayer::ContentFront);
    const Rect2D rect(0.f,0.f,p.canvasSize.x,height);
    p.mainMenuRect=rect; p.mainMenuFrame=frame_;
    const size_t inspectStart=p.draw.Size();
    p.draw.AddRect(rect,UITheme_FloatingFill(t),UIDrawLayer::PanelBack);
    p.draw.AddRect(Rect2D(0.f,height-1.f,rect.width,1.f),t.panel.colors.normalBorder,UIDrawLayer::PanelChrome);
    UIContextImpl::Layout l;
    l.bounds=Rect2D(8.f,4.f,std::max(0.f,rect.width-16.f),height-8.f);
    l.x=l.bounds.x; l.y=l.rowBottom=l.contentTop=l.bounds.y;
    l.previousScope=p.scope; l.id=GetId("scope"); p.scope=l.id;
    p.InspectChrome("Main menu bar",p.ids.back(),rect,inspectStart,p.ids.back(),p.scope);
    p.layouts.push_back(l);
    p.menuBar=true; p.menuBarId=p.ids.back();
    return true;
}
void UIContext::EndMainMenuBar()
{
    auto& p=*impl_; assert(!p.layouts.empty());
    p.menuBar=false; p.scope=p.layouts.back().previousScope; p.layouts.pop_back();
    p.draw.PopStack(); PopId();
}
Rect2D UIContext::WorkArea() const
{
    const auto& p=*impl_; const float top=p.MenuTop();
    return Rect2D(0.f,top,p.canvasSize.x,std::max(0.f,p.canvasSize.y-top));
}
bool UIContext::MenuItem(const char* label,const char* shortcut,bool checked,bool enabled)
{
    BeginDisabled(!enabled); const bool chosen=MenuItem(label,shortcut,checked); EndDisabled(); return chosen;
}
void UIContext::EndMenu() { EndPopup(); }
bool UIContext::MenuItem(const char* label,const char* shortcut,bool checked)
{
    UIContextImpl::InspectionScope inspection(*impl_, label);
    auto& p=*impl_; SetNextItemWidth(-1); const bool clicked=Selectable(label,checked);
    if(shortcut && *shortcut) {
        const auto m=p.Measure(shortcut); auto r=p.last; r.x=r.x+r.width-m.x-8; r.width=m.x; p.Text(r,shortcut);
        // The row fills the popup; its natural width must also fit the shortcut.
        const auto& pad=p.theme->button.padding;
        p.ReportNaturalRight(p.last.x+p.Measure(VisibleLabel(label)).x+pad.left+pad.right+p.theme->layout.itemGap+m.x+8);
    }
    if(clicked) CloseCurrentPopup(); return clicked;
}

// ---------------------------------------------------------------- disabled scopes
void UIContext::BeginDisabled(bool disabled)
{
    impl_->disabledScopes.push_back(disabled);
    if(disabled) ++impl_->disabledDepth;
}
void UIContext::EndDisabled()
{
    auto& p=*impl_; assert(!p.disabledScopes.empty());
    if(p.disabledScopes.empty()) return;
    if(p.disabledScopes.back()) --p.disabledDepth;
    p.disabledScopes.pop_back();
}

// ---------------------------------------------------------------- item state
const UIContextImpl::Item* UIContextImpl::CurrentItem() const
{
    if(!lastId) return nullptr;
    for(auto it=items.rbegin();it!=items.rend();++it) if(it->id==lastId) return &*it;
    return nullptr;
}
const UIContextImpl::Item* UIContextImpl::PreviousItem(UIId id) const
{
    for(const auto& item:previous) if(item.id==id) return &item;
    return nullptr;
}
void UIContextImpl::NoteId(UIId id,const Rect2D& rect)
{
    uint64_t& seen=seenIds[id];
    if(seen!=owner.frame_) { seen=owner.frame_; return; }
    ++duplicates;
    if(markDuplicates) draw.AddBorder(rect,Vec4(1.f,.02f,.02f,1.f),2.f,UIDrawLayer::ContentFront,100);
    if(reportedIds.insert(id).second)
        LOG_WARN("gui: two widgets have the same id (\"%s\"); put PushId / PopId around them or give one a \"##name\"",
            itemLabel ? itemLabel : "");
}
// Fixes what the newest widget ended this frame as, before a later one can take the focus.
void UIContextImpl::SealItem()
{
    if(items.empty() || items.back().sealed) return;
    auto& item=items.back();
    item.sealed=true; item.engaged=Engaged(item);
    if(!item.engaged) return;
    const Item* before=PreviousItem(item.id);
    item.pendingEdit=item.edited || (before && before->engaged && before->pendingEdit);
}
bool UIContextImpl::Edited(bool changed)
{
    if(changed && lastId)
        for(auto it=items.rbegin();it!=items.rend();++it) if(it->id==lastId) { it->edited=true; break; }
    return changed;
}
void UIContextImpl::GripInteract(UIId id,const Rect2D& rect)
{
    const UIId keepFocus=focus, keepWindow=focusedWindow;
    Interact(id,rect);
    items.back().skipNav=true;
    if(focus==id) { focus=keepFocus==id ? 0 : keepFocus; if(focus) focusedWindow=keepWindow; }
}
size_t UIContext::DuplicateIds() const { return impl_->lastDuplicates; }
void UIContext::MarkDuplicateIds(bool enabled) { impl_->markDuplicates=enabled; }
bool UIContext::IsItemHovered(bool evenDisabled) const { return impl_->Hover(impl_->last,evenDisabled); }
bool UIContext::IsItemFocused() const { return impl_->lastId && impl_->focus==impl_->lastId && !impl_->Disabled(); }
bool UIContext::IsItemActive() const { const auto* item=impl_->CurrentItem(); return item && impl_->Engaged(*item); }
bool UIContext::IsItemActivated() const
{
    const auto* item=impl_->CurrentItem(); if(!item) return false;
    const auto* before=impl_->PreviousItem(item->id);
    return item->tapped || (impl_->Engaged(*item) && !(before && before->engaged));
}
bool UIContext::IsItemDeactivated() const
{
    const auto* item=impl_->CurrentItem(); if(!item) return false;
    const auto* before=impl_->PreviousItem(item->id);
    return item->tapped || (!impl_->Engaged(*item) && before && before->engaged);
}
bool UIContext::IsItemDeactivatedAfterEdit() const
{
    const auto* item=impl_->CurrentItem(); if(!item || impl_->Engaged(*item)) return false;
    const auto* before=impl_->PreviousItem(item->id);
    return item->edited || (before && before->engaged && before->pendingEdit);
}
bool UIContext::IsItemDoubleClicked() const { return impl_->input->mouse.leftDoubleClicked && impl_->Hover(impl_->last); }
bool UIContext::IsItemSubmitted() const { return impl_->lastId && impl_->submittedId==impl_->lastId; }
bool UIContext::IsAnyItemActive() const
{
    const auto& p=*impl_; if(p.active) return true;
    if(!p.focus) return false;
    for(const auto& item:p.items) if(item.id==p.focus) return item.text;
    const auto* before=p.PreviousItem(p.focus);
    return before && before->text;
}
bool UIContext::IsWindowFocused() const { return impl_->currentWindow && impl_->focusedWindow==impl_->currentWindow; }
bool UIContext::WantsPointer() const
{
    const auto& p=*impl_;
    const float x=(float)p.input->mouse.pos.x, y=(float)p.input->mouse.pos.y;
    return p.pointerWindow || p.draggingWindow || p.active || p.hot || p.modalWindow || !p.popups.empty() ||
        (p.MenuTop()>0.f && Inside(p.mainMenuRect,x,y));
}
void UIContext::SetItemDefaultFocus()
{
    auto& p=*impl_; if(!p.lastId || p.Disabled()) return;
    if(!p.popupScopes.empty()) {
        auto* popup=p.FindPopup(p.popupScopes.back());
        if(!popup || popup->defaultFocusGiven) return;
        popup->defaultFocusGiven=true; p.focus=p.lastId;
        return;
    }
    auto* window=p.FindWindow(p.currentWindow);
    if(!window || window->defaultFocusGiven || !p.popups.empty()) return;
    window->defaultFocusGiven=true; p.focus=p.lastId; p.focusedWindow=p.currentWindow;
}
void UIContext::FocusNextItem() { impl_->focusNext=true; }
void UIContext::ScrollToItem()
{
    auto& p=*impl_;
    // The nearest scrolling container; a table cell is inside one, not one itself.
    for(auto it=p.layouts.rbegin();it!=p.layouts.rend();++it) {
        if(it->popup) return;
        if(!it->child) continue;
        auto& bar=GetState<UIContextImpl::Child>(it->id).bar;
        const float above=it->bounds.y-p.last.y, below=p.last.y+p.last.height-(it->bounds.y+it->bounds.height);
        if(above>0.f) bar.scrollY=std::max(0.f,bar.scrollY-above);
        else if(below>0.f) bar.scrollY+=below;
        return;
    }
}

// ---------------------------------------------------------------- layout helpers
float UIContextImpl::RightEdge() const
{
    const auto& l=layouts.back();
    if(l.columns.empty()) return l.bounds.x+l.bounds.width;
    float right=l.bounds.x;
    for(int i=0;i<=l.column;++i) right+=l.columns[i]+(i ? theme->row.columnGap : 0.f);
    return right;
}
Vec2 UIContext::ContentAvailable() const
{
    const auto& p=*impl_; const auto& l=p.layouts.back();
    return Vec2(std::max(0.f,p.RightEdge()-l.x),std::max(0.f,l.bounds.y+l.bounds.height-l.y));
}
void UIContext::Dummy(Vec2 size) { impl_->Allocate(std::max(0.f,size.x),size.y); impl_->lastId=0; }
bool UIContext::BeginWindow(const char* id,const Rect2D& rect,unsigned flags,bool& open)
{
    impl_->windowOpen=&open;
    return impl_->BeginStatefulWindow(id,rect,flags|UIWindow_CloseButton);
}

// ---------------------------------------------------------------- shortcuts
namespace {
struct KeyName { const char* name; uint32_t key; };
constexpr KeyName kKeyNames[] = {
    {"SPACE",0x20},{"ENTER",UIEditKey::Enter},{"RETURN",UIEditKey::Enter},{"ESC",UIEditKey::Escape},{"ESCAPE",UIEditKey::Escape},
    {"TAB",UIEditKey::Tab},{"BACKSPACE",UIEditKey::Backspace},{"DELETE",UIEditKey::Delete},{"DEL",UIEditKey::Delete},{"INSERT",0x2D},
    {"LEFT",UIEditKey::Left},{"RIGHT",UIEditKey::Right},{"UP",UIEditKey::Up},{"DOWN",UIEditKey::Down},
    {"HOME",UIEditKey::Home},{"END",UIEditKey::End},{"PAGEUP",UIEditKey::PageUp},{"PAGE UP",UIEditKey::PageUp},
    {"PAGEDOWN",UIEditKey::PageDown},{"PAGE DOWN",UIEditKey::PageDown},
    {",",0xBC},{"COMMA",0xBC},{".",0xBE},{"PERIOD",0xBE},{"-",0xBD},{"MINUS",0xBD},{"=",0xBB},{"PLUS",0xBB},
    {";",0xBA},{"/",0xBF},{"`",0xC0},{"[",0xDB},{"\\",0xDC},{"]",0xDD},{"'",0xDE} };

// "Ctrl+Shift+S" to a virtual key and modifiers; false for a name it does not know.
bool ParseKeys(const char* text,uint32_t& key,uint32_t& mods)
{
    key=mods=0;
    std::string rest=text ? text : "";
    for(auto& c:rest) if(c>='a' && c<='z') c=(char)(c-'a'+'A');
    for(;;) {
        const size_t plus=rest.find('+');
        if(plus==std::string::npos || plus==0) break;
        const std::string part=rest.substr(0,plus);
        if(part=="CTRL" || part=="CONTROL") mods|=UI_KEYMOD_CTRL;
        else if(part=="SHIFT") mods|=UI_KEYMOD_SHIFT;
        else if(part=="ALT") mods|=UI_KEYMOD_ALT;
        else return false;
        rest=rest.substr(plus+1);
    }
    if(rest=="+") { key=0xBB; return true; }
    if(rest.size()==1 && ((rest[0]>='A' && rest[0]<='Z') || (rest[0]>='0' && rest[0]<='9'))) { key=(uint32_t)rest[0]; return true; }
    if(rest.size()>=2 && rest.size()<=3 && rest[0]=='F' && rest[1]>='1' && rest[1]<='9') {
        int number=rest[1]-'0';
        if(rest.size()==3) { if(rest[2]<'0' || rest[2]>'9') return false; number=number*10+(rest[2]-'0'); }
        if(number>24) return false;
        key=0x70u+(uint32_t)(number-1); return true;
    }
    for(const auto& known:kKeyNames) if(rest==known.name) { key=known.key; return true; }
    return false;
}
// What a focused text field does with the key itself.
bool FieldUses(uint32_t key,uint32_t mods)
{
    if(key>=0x70 && key<0x88) return false;
    if(!UIKeyMods_IsShortcut(mods)) return true;
    for(const uint32_t used:{(uint32_t)'A',(uint32_t)'C',(uint32_t)'X',(uint32_t)'V',(uint32_t)'Z',(uint32_t)'Y',UIEditKey::Left,UIEditKey::Right,
        UIEditKey::Up,UIEditKey::Down,UIEditKey::Home,UIEditKey::End,UIEditKey::Backspace,UIEditKey::Delete,UIEditKey::Enter})
        if(key==used) return true;
    return false;
}
bool NavigationFor(uint32_t key,UINavigationKey& out)
{
    switch(key) {
    case UIEditKey::Left: out=UINavigationKey::Left; return true;
    case UIEditKey::Right: out=UINavigationKey::Right; return true;
    case UIEditKey::Up: out=UINavigationKey::Up; return true;
    case UIEditKey::Down: out=UINavigationKey::Down; return true;
    case UIEditKey::Home: out=UINavigationKey::Home; return true;
    case UIEditKey::End: out=UINavigationKey::End; return true;
    case UIEditKey::PageUp: out=UINavigationKey::PageUp; return true;
    case UIEditKey::PageDown: out=UINavigationKey::PageDown; return true;
    case UIEditKey::Enter: out=UINavigationKey::Accept; return true;
    default: return false;
    }
}
}
bool UIContext::Shortcut(const char* keys,bool repeat)
{
    auto& p=*impl_; uint32_t key=0,mods=0;
    if(!ParseKeys(keys,key,mods)) { assert(!"UIContext::Shortcut: unknown key name"); return false; }
    p.askedKeys.push_back({key,mods});
    if(p.consumed || !p.popups.empty() || p.modalWindow || p.Disabled()) return false;
    if(UITextInputEvents::AnyFocused() && FieldUses(key,mods)) return false;
    auto& presses=p.input->keyPresses; bool pressed=false;
    for(auto it=presses.begin();it!=presses.end();) {
        if(it->key==key && it->mods==mods && (repeat || !it->repeat)) { pressed=true; it=presses.erase(it); }
        else ++it;
    }
    return pressed;
}
// A plain key the program uses as a shortcut does not also move the focus.
void UIContextImpl::ReleaseShortcutKeys(std::vector<UINavigationKey>& heldKeys)
{
    if(!popups.empty() || modalWindow || UITextInputEvents::AnyFocused()) return;
    for(const auto& asked:lastAskedKeys) {
        UINavigationKey key;
        if(asked.second!=0 || !NavigationFor(asked.first,key)) continue;
        nav.erase(std::remove(nav.begin(),nav.end(),key),nav.end());
        heldKeys.erase(std::remove(heldKeys.begin(),heldKeys.end(),key),heldKeys.end());
    }
}
