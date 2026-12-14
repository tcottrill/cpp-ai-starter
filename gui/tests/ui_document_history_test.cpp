// SPDX-License-Identifier: MIT
#include "ui_document_history.h"
#include <iostream>
using namespace UIDocument;
int failures=0;
void Check(bool c,const char* text) { if(!c){++failures;std::cerr<<"FAIL: "<<text<<'\n';} }
int main() {
    Document d; Node w; w.id="main"; w.kind="window"; Node child; child.id="button";child.kind="button"; w.children={child}; d.root.children={w};
    History h; h.Reset(d); h.MarkSaved();
    for(int i=0;i<60;++i)h.BeginEdit().root.children[0].x=float(i);
    Check(h.CommitEdit()&&h.Dirty(),"drag commits and dirties document");
    Check(h.Undo()&&h.Current().root.children[0].x==0&&!h.Dirty(),"one undo restores entire drag and saved state");
    Check(h.Redo()&&h.Current().root.children[0].x==59,"redo restores drag");
    h.BeginEdit(); Check(!h.CommitEdit(),"no-op does not create transaction");
    h.BeginEdit().theme="forest";h.CancelEdit();Check(h.Current().theme=="kenney","cancel restores pre-edit document");
    h.Undo();h.BeginEdit().theme="forest";h.CommitEdit();Check(!h.Redo(),"new edit invalidates redo");
    Diagnostics errors;
    Check(DuplicateNode(d,"main",errors)&&d.root.children.size()==2,"duplicate adds sibling");
    if(d.root.children.size()==2)Check(d.root.children[1].id!="main"&&d.root.children[1].children[0].id!="button","duplicate regenerates every ID");
    Check(!ReparentNode(d,"main","button",errors),"reparent cannot make cycle");
    Node command; command.id="open";command.kind="button";command.target="main"; d.root.children[1].children.push_back(command);
    Check(!DeleteNode(d,"main",errors),"referenced window deletion rejected");
    Check(DeleteNode(d,"open",errors)&&DeleteNode(d,"main",errors),"unreferenced node deleted");
    Check(!DeleteNode(d,"root",errors),"root cannot be deleted");
    Document layout;Node parent;parent.id="window";parent.kind="window";parent.layout="column";parent.padding=10;Node row;row.id="row";parent.children={row};layout.root.children={parent};ResolvedTree tree;ResolvedNode resolved;resolved.id="window";resolved.rect=Rect2D(100,100,500,400);resolved.content=Rect2D(110,152,480,338);ResolvedNode childGeometry;childGeometry.id="row";childGeometry.rect=Rect2D(110,152,100,30);resolved.children={childGeometry};tree.root.children={resolved};
    Check(ConvertLayout(layout,"window","free",tree,errors)&&Find(layout.root,"row")->y==0,"conversion to free preserves title-bar content offset");
    Node second=row;second.id="second";Node third=row;third.id="third";auto* container=Find(layout.root,"window");container->layout="column";container->children.push_back(second);container->children.push_back(third);ResolvedNode middle=childGeometry;middle.id="second";middle.rect.y=200;ResolvedNode last=middle;last.id="third";last.rect.y=250;tree.root.children[0].children.push_back(middle);tree.root.children[0].children.push_back(last);
    Check(ReorderNode(layout,"third",Vec2(110,100),tree)&&Find(layout.root,"window")->children[0].id=="third","managed child can be dropped before first sibling");
    auto* stretched=Find(layout.root,"row");stretched->anchorX="stretch";
    Check(ResizeNode(layout,"row",Vec2(140,50),tree)&&Find(layout.root,"row")->anchorX=="start"&&Find(layout.root,"row")->x==0&&Find(layout.root,"row")->width==140,"resizing stretch axis preserves visible origin and changes size");
    {
        History open;open.Reset(d);open.BeginEdit().theme="sunset";
        Check(open.Dirty(),"dirty state sees edits inside an open transaction");open.CancelEdit();Check(!open.Dirty(),"dirty state clears after cancelling the transaction");
    }
    {
        // Hidden siblings have no resolved geometry but still occupy vector slots.
        Document hidden;Node column;column.id="column";column.kind="window";column.layout="column";Node a;a.id="hiddenA";a.kind="button";a.visible=false;Node b=a;b.id="B";b.visible=true;Node c=b;c.id="C";column.children={a,b,c};hidden.root.children={column};
        ResolvedTree geometry;ResolvedNode window;window.id="column";window.rect=Rect2D(0,0,400,400);window.content=window.rect;ResolvedNode rb;rb.id="B";rb.rect=Rect2D(0,150,100,30);ResolvedNode rc=rb;rc.id="C";rc.rect.y=200;window.children={rb,rc};geometry.root.children={window};
        auto& kids=Find(hidden.root,"column")->children;
        Check(ReorderNode(hidden,"C",Vec2(10,140),geometry)&&kids.size()==3&&kids[0].id=="hiddenA"&&kids[1].id=="C"&&kids[2].id=="B","reorder slot counts hidden siblings so the drop lands before the visible target");
    }
    {
        Document self;Node tools;tools.id="tools";tools.kind="window";Node pin;pin.id="pin";pin.kind="button";pin.target="tools";tools.children={pin};self.root.children={tools};
        Check(DeleteNode(self,"tools",errors)&&self.root.children.empty(),"window referenced only from inside itself can be deleted");
    }
    {
        Document nudge;Node window;window.id="window";window.kind="window";Node right;right.id="right";right.kind="button";right.anchorX="end";right.x=20;Node rowNode;rowNode.id="managed";rowNode.kind="row";Node inRow;inRow.id="inRow";inRow.kind="button";rowNode.children={inRow};window.children={right,rowNode};nudge.root.children={window};
        Check(NudgeNode(nudge,"right",Vec2(1,0))&&Find(nudge.root,"right")->x==19,"right arrow moves an end-anchored widget right");
        Check(NudgeNode(nudge,"right",Vec2(0,-10))&&Find(nudge.root,"right")->y==-10,"up arrow on a start-anchored axis moves up");
        Check(!NudgeNode(nudge,"inRow",Vec2(1,0))&&Find(nudge.root,"inRow")->x==0,"nudge is rejected inside managed rows instead of recording a no-op edit");
        Check(!NudgeNode(nudge,"root",Vec2(1,0)),"root cannot be nudged");
    }
    {
        // Content (110,152,480,338): an end anchor with offset 20 and width 100 starts at x=470.
        Document anchored;Node window;window.id="window";window.kind="window";Node end;end.id="end";end.kind="button";end.anchorX="end";end.x=20;end.width=100;end.anchorY="center";end.y=0;end.height=40;window.children={end};anchored.root.children={window};
        ResolvedTree geometry;ResolvedNode outer;outer.id="window";outer.rect=Rect2D(100,100,500,400);outer.content=Rect2D(110,152,480,338);ResolvedNode inner;inner.id="end";inner.rect=Rect2D(470,301,100,40);outer.children={inner};geometry.root.children={outer};
        auto* node=Find(anchored.root,"end");
        Check(ResizeNode(anchored,"end",Vec2(150,60),geometry)&&node->anchorX=="end"&&node->width==150&&node->x==-30,"resizing an end-anchored widget keeps its left edge under the handle");
        Check(node->anchorY=="center"&&node->height==60&&node->y==10,"resizing a centered widget keeps its top edge under the handle");
    }
    std::cout<<"history: "<<failures<<" failures\n";return failures?1:0;
}
