// SPDX-License-Identifier: MIT
#include "ui_document_workflow.h"
#include <iostream>
using namespace UIDocument;
int main() {
    int failures=0,performed=0,saves=0;bool saveOK=false;
    auto check=[&](bool c,const char* s){if(!c){++failures;std::cerr<<"FAIL: "<<s<<'\n';}};
    History h;h.Reset(Document{});h.BeginEdit().theme="forest";h.CommitEdit();
    DesignerWorkflow flow(h,[&]{++saves;if(saveOK)h.MarkSaved();return saveOK;},[&](Operation,const std::string&){++performed;return true;});
    check(!flow.Request(Operation::Close)&&flow.Pending()&&performed==0,"dirty close requires a decision");
    check(!flow.ResolveUnsaved(Choice::Save)&&performed==0&&h.Dirty()&&flow.Pending(),"failed save preserves dirty document and blocks close");
    check(!flow.ResolveUnsaved(Choice::Cancel)&&!flow.Pending()&&performed==0,"cancel abandons pending operation");
    flow.Request(Operation::NewSettings);check(flow.ResolveUnsaved(Choice::Discard)&&performed==1,"discard resumes pending new once");
    check(!flow.ResolveUnsaved(Choice::Discard)&&performed==1,"completed operation cannot repeat");
    flow.Request(Operation::Open,"test.json");saveOK=true;
    check(flow.ResolveUnsaved(Choice::Save)&&performed==2&&saves==2&&!h.Dirty(),"successful save resumes open once");
    std::cout<<"workflow: "<<failures<<" failures\n";return failures?1:0;
}
