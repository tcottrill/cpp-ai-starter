// SPDX-License-Identifier: MIT
#include "ui_document.h"
#include <iostream>
using namespace UIDocument;
int main(int argc,char** argv){
    int failures=0;auto check=[&](bool c,const char* s){if(!c){++failures;std::cerr<<"FAIL: "<<s<<'\n';}};
    if(argc!=2)return 2;
    auto root=std::filesystem::path(argv[1]);Document d;Diagnostics errors;
    check(Load(root/"data/ui/screens/settings.json",d,errors),"settings starter loads and validates");
    if(errors.empty()){
        auto* w=Find(d.root,"settings");check(w&&!w->movable&&!w->resizable,"settings defaults to fixed window");
        for(auto id:{"video","sound","input","game","resolution","master","apply","cancel","defaults"})check(Find(d.root,id)!=nullptr,"settings required control exists");
    }
    check(Load(root/"data/ui/screens/application.json",d,errors),"application starter loads and validates");
    if(errors.empty()){
        auto* w=Find(d.root,"application");check(w&&w->movable&&w->resizable,"application defaults movable and resizable");
        auto* about=Find(d.root,"about");check(about&&about->modal&&!about->movable&&!about->visible,"About defaults hidden fixed modal");
        for(auto id:{"fileMenu","viewMenu","helpMenu","themeMenu","statusToggle","themeDark","themeLight","openTools","tools","openAbout"})check(Find(d.root,id)!=nullptr,"application menu control exists");
    }
    std::cout<<"templates: "<<failures<<" failures\n";return failures?1:0;
}
