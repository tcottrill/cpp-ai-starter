// SPDX-License-Identifier: MIT
#include "ui_document_history.h"
#include <algorithm>
#include <map>
#include <set>
namespace UIDocument {
void History::Reset(Document d) { current_=std::move(d); before_=Document{}; undo_.clear();redo_.clear();editing_=false;MarkSaved(); }
Document& History::BeginEdit() { if(!editing_){before_=current_;editing_=true;}return current_; }
bool History::CommitEdit() {
    if(!editing_)return false;editing_=false;dirtyKnown_=false;
    if(Serialize(before_)==Serialize(current_))return false;
    undo_.push_back(std::move(before_));if(undo_.size()>100)undo_.erase(undo_.begin());redo_.clear();return true;
}
void History::CancelEdit() { if(editing_){current_=std::move(before_);editing_=false;dirtyKnown_=false;} }
bool History::Undo() { if(editing_)CommitEdit();if(undo_.empty())return false;dirtyKnown_=false;redo_.push_back(std::move(current_));current_=std::move(undo_.back());undo_.pop_back();return true; }
bool History::Redo() { if(editing_)CommitEdit();if(redo_.empty())return false;dirtyKnown_=false;undo_.push_back(std::move(current_));current_=std::move(redo_.back());redo_.pop_back();return true; }
void History::MarkSaved() { saved_=Serialize(current_);dirty_=false;dirtyKnown_=!editing_; }
// Outside a transaction the document only changes through the methods above,
// so the comparison is cached; an open transaction may be mutated at any time.
bool History::Dirty() const {
    if(editing_)return saved_!=Serialize(current_);
    if(!dirtyKnown_){dirty_=saved_!=Serialize(current_);dirtyKnown_=true;}
    return dirty_;
}
namespace {
Node* Parent(Node& n,const std::string& id) { for(auto& c:n.children)if(c.id==id)return &n;for(auto& c:n.children)if(auto* p=Parent(c,id))return p;return nullptr; }
template<class F> void Walk(Node& n,const F& f) { f(n);for(auto& c:n.children)Walk(c,f); }
bool Fail(Diagnostics& e,const std::string& id,const char* message){e.push_back({id,"edit",message});return false;}
const ResolvedNode* Geometry(const ResolvedNode& n,const std::string& id) { if(n.id==id)return &n;for(auto& c:n.children)if(auto* p=Geometry(c,id))return p;return nullptr; }
bool Managed(const Node& parent) { return parent.kind=="row"||parent.kind=="column"||parent.layout=="row"||parent.layout=="column"; }
// Recomputes an end/center anchor offset so the node's leading edge stays at position.
void KeepLeadingEdge(const std::string& anchor,float& offset,float origin,float available,float position,float size)
{
    if(anchor=="end")offset=origin+available-size-position;
    else if(anchor=="center")offset=position-origin-(available-size)*.5f;
}
}
bool ReorderNode(Document& d,const std::string& id,Vec2 pointer,const ResolvedTree& tree){
    auto* parent=Parent(d.root,id);if(!parent)return false;bool horizontal=parent->kind=="row"||parent->layout=="row";
    auto& children=parent->children;auto from=std::find_if(children.begin(),children.end(),[&](const Node& n){return n.id==id;});if(from==children.end())return false;
    Node moving=*from;children.erase(from);size_t slot=children.size();
    // Slot is a vector index: siblings without geometry (hidden) still occupy one.
    for(size_t i=0;i<children.size();++i){auto* r=Geometry(tree.root,children[i].id);if(!r)continue;float center=horizontal?r->rect.x+r->rect.width*.5f:r->rect.y+r->rect.height*.5f;if((horizontal?pointer.x:pointer.y)<center){slot=i;break;}}
    children.insert(children.begin()+slot,std::move(moving));return true;
}
bool ResizeNode(Document& d,const std::string& id,Vec2 size,const ResolvedTree& tree){
    auto* node=Find(d.root,id);auto* parent=Parent(d.root,id);auto* rect=Geometry(tree.root,id);if(!node||!parent||!rect)return false;auto* outer=Geometry(tree.root,parent->id);if(!outer)return false;
    if(node->anchorX=="stretch"){node->anchorX="start";node->x=rect->rect.x-outer->content.x;}
    if(node->anchorY=="stretch"){node->anchorY="start";node->y=rect->rect.y-outer->content.y;}
    node->width=std::max(std::max(8.f,node->minWidth),size.x);node->height=std::max(std::max(8.f,node->minHeight),size.y);node->sizing="fixed";
    if(!Managed(*parent)){
        KeepLeadingEdge(node->anchorX,node->x,outer->content.x,outer->content.width,rect->rect.x,node->width);
        KeepLeadingEdge(node->anchorY,node->y,outer->content.y,outer->content.height,rect->rect.y,node->height);
    }
    return true;
}
bool NudgeNode(Document& d,const std::string& id,Vec2 delta){
    auto* node=Find(d.root,id);auto* parent=Parent(d.root,id);if(!node||!parent||Managed(*parent))return false;
    node->x+=node->anchorX=="end"?-delta.x:delta.x;node->y+=node->anchorY=="end"?-delta.y:delta.y;return true;
}
bool DuplicateNode(Document& d,const std::string& id,Diagnostics& e) {
    auto* parent=Parent(d.root,id);auto* source=Find(d.root,id);if(!parent||!source)return Fail(e,id,"Cannot duplicate root or missing node");
    Node copy=*source;std::set<std::string> used;Walk(d.root,[&](Node& n){used.insert(n.id);});std::map<std::string,std::string> rename;
    Walk(copy,[&](Node& n){auto original=n.id;int i=1;do{n.id=original+"_"+std::to_string(i++);}while(used.count(n.id));used.insert(n.id);rename[original]=n.id;});
    Walk(copy,[&](Node& n){if(rename.count(n.target))n.target=rename[n.target];});
    parent->children.push_back(std::move(copy));return true;
}
bool DeleteNode(Document& d,const std::string& id,Diagnostics& e) {
    auto* parent=Parent(d.root,id);if(!parent)return Fail(e,id,"Cannot delete root or missing node");
    auto* source=Find(d.root,id);std::set<std::string> ids;Walk(*source,[&](Node& n){ids.insert(n.id);});bool referenced=false;
    // References from inside the deleted subtree disappear with it.
    Walk(d.root,[&](Node& n){if(!ids.count(n.id)&&ids.count(n.target))referenced=true;});
    if(referenced)return Fail(e,id,"Remove window target references before deleting");
    auto& v=parent->children;v.erase(std::remove_if(v.begin(),v.end(),[&](const Node& n){return n.id==id;}),v.end());return true;
}
bool ReparentNode(Document& d,const std::string& id,const std::string& target,Diagnostics& e) {
    auto* source=Find(d.root,id);auto* parent=Parent(d.root,id);if(!source||!parent||!Find(d.root,target)||Find(*source,target))return Fail(e,id,"Missing parent or cyclic move");
    auto candidate=d;auto* old=Parent(candidate.root,id);Node moving=*Find(candidate.root,id);
    auto& v=old->children;v.erase(std::remove_if(v.begin(),v.end(),[&](const Node& n){return n.id==id;}),v.end());
    Find(candidate.root,target)->children.push_back(std::move(moving));
    if(!Validate(candidate,e))return false;d=std::move(candidate);return true;
}
bool ConvertLayout(Document& d,const std::string& id,const std::string& mode,const ResolvedTree& tree,Diagnostics& e) {
    if(mode!="free"&&mode!="row"&&mode!="column")return Fail(e,id,"Invalid layout mode");
    auto* n=Find(d.root,id);auto* r=Geometry(tree.root,id);if(!n||!r)return Fail(e,id,"Node has no resolved layout");
    for(auto& c:n->children)if(auto* cr=Geometry(*r,c.id)) {
        c.width=cr->rect.width;c.height=cr->rect.height;c.sizing="fixed";
        if(mode=="free") {c.x=cr->rect.x-r->content.x;c.y=cr->rect.y-r->content.y;c.anchorX=c.anchorY="start";}
    }
    n->layout=mode;if(n->kind=="row"||n->kind=="column")n->kind="panel";return true;
}
}
