// SPDX-License-Identifier: MIT
#include "ui_document_workflow.h"
namespace UIDocument {
bool DesignerWorkflow::Request(Operation operation,const std::string& path) {
    if(pending_)return false;
    if(history_.Editing())history_.CommitEdit();
    if(!history_.Dirty())return perform_(operation,path);
    pending_=true;operation_=operation;path_=path;return false;
}
bool DesignerWorkflow::ResolveUnsaved(Choice choice) {
    if(!pending_)return false;
    if(choice==Choice::Cancel){pending_=false;return false;}
    if(choice==Choice::Save&&!save_())return false;
    auto operation=operation_;auto path=path_;pending_=false;
    return perform_(operation,path);
}
}
