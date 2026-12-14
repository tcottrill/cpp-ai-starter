// SPDX-License-Identifier: MIT
#pragma once
#include "ui_document_history.h"
#include <functional>
namespace UIDocument {
enum class Operation { NewSettings, NewApplication, Open, Close };
enum class Choice { Save, Discard, Cancel };
class DesignerWorkflow {
public:
    DesignerWorkflow(History& h,std::function<bool()> save,std::function<bool(Operation,const std::string&)> perform):history_(h),save_(std::move(save)),perform_(std::move(perform)){}
    bool Request(Operation,const std::string& path={});
    bool ResolveUnsaved(Choice);
    bool Pending() const { return pending_; }
private:
    History& history_;
    std::function<bool()> save_;
    std::function<bool(Operation,const std::string&)> perform_;
    Operation operation_=Operation::Close;
    std::string path_;
    bool pending_=false;
};
}
