// SPDX-License-Identifier: MIT
#pragma once
#include "ui_document_layout.h"
namespace UIDocument {
class History {
public:
    void Reset(Document);
    const Document& Current() const { return current_; }
    Document& BeginEdit();
    bool CommitEdit();
    void CancelEdit();
    bool Undo();
    bool Redo();
    void MarkSaved();
    bool Dirty() const;
    bool Editing() const { return editing_; }
private:
    Document current_, before_;
    std::vector<Document> undo_, redo_;
    std::string saved_;
    bool editing_ = false;
    mutable bool dirty_ = false, dirtyKnown_ = false;
};
bool DuplicateNode(Document&,const std::string&,Diagnostics&);
bool DeleteNode(Document&,const std::string&,Diagnostics&);
bool ReparentNode(Document&,const std::string&,const std::string&,Diagnostics&);
bool ConvertLayout(Document&,const std::string&,const std::string&,const ResolvedTree&,Diagnostics&);
bool ReorderNode(Document&,const std::string&,Vec2,const ResolvedTree&);
bool ResizeNode(Document&,const std::string&,Vec2,const ResolvedTree&);
// Moves a node by a visual delta in a free-layout parent, honouring end anchors.
// False (and unchanged) for the root or a child of a managed row/column.
bool NudgeNode(Document&,const std::string&,Vec2 delta);
}
