// SPDX-License-Identifier: MIT
#include "ui_document.h"
#include <iostream>
#include <limits>
using namespace UIDocument;
int failures = 0;
void Check(bool condition, const char* name) { if (!condition) { ++failures; std::cerr << "FAIL: " << name << '\n'; } }
int main()
{
    Document document; Diagnostics errors;
    const std::string valid = R"({"version":1,"canvas":[1920,1080],"theme":"kenney","root":{"id":"root","kind":"root","children":[{"id":"main","kind":"window","movable":false,"resizable":true,"children":[{"id":"choice","kind":"dropdown","options":[{"value":"medium","label":"Medium"}],"value":"medium"}]}]}})";
    Check(Parse(valid, document, errors), "valid document parses");
    if (failures) return 1;
    Check(!document.root.children[0].movable && document.root.children[0].resizable, "movement and resizing round trip independently");
    Document copy;
    Check(Parse(Serialize(document), copy, errors), "serialized document parses");
    Check(copy.root.children[0].children[0].options[0].value == "medium", "options keep stable string values");
    auto original = Serialize(document);
    Check(!Parse("{", document, errors) && Serialize(document) == original, "invalid open preserves current document");
    Check(!Parse(R"({"version":9})", document, errors), "unknown version rejected");
    Check(!Parse(R"({"version":1.5,"root":{"id":"root","kind":"root"}})",copy,errors),"fractional schema version rejected");
    copy=document;copy.style["unknown.property"]=4;
    Check(!Validate(copy,errors),"unknown style property rejected before load/save");
    copy=document;copy.style["text.color"]=Json::array({1.5,0,0,1});
    Check(!Validate(copy,errors),"out of range style color rejected");
    copy=document;Node leafChild;leafChild.id="leafChild";copy.root.children[0].children[0].children.push_back(leafChild);
    Check(!Validate(copy,errors),"leaf widgets cannot contain invisible child controls");
    copy=document;copy.root.children[0].id = "root";
    Check(!Validate(copy, errors), "duplicate IDs rejected");
    copy = document; copy.root.children[0].width = std::numeric_limits<float>::infinity();
    Check(!Validate(copy, errors), "nonfinite geometry rejected");
    copy = document; copy.root.children[0].kind = "unknown";
    Check(!Validate(copy, errors), "unknown node kind rejected");
    copy = document; copy.root.children[0].children[0].target = "missing";
    Check(!Validate(copy, errors), "missing target rejected");
    Check(!Parse(R"({"version":1,"root":{"id":"root","kind":"root","movable":"yes"}})", copy, errors), "wrong property types rejected");
    copy = document; copy.root.children[0].minimum = 5; copy.root.children[0].maximum = 2;
    Check(!Validate(copy, errors), "reversed range rejected");
    copy = document; copy.canvas.x = 16385;
    Check(!Validate(copy, errors), "oversized canvas rejected");
    copy = document; copy.root.children[0].children[0].options.push_back({"medium","Other label"});
    Check(!Validate(copy, errors), "duplicate option values rejected");
    copy = document; copy.root.children[0].children[0].kind = "window";
    Check(!Validate(copy, errors), "nested window hierarchy rejected");
    copy = document;
    Node* leaf = &copy.root.children[0];
    for (int i=0;i<65;++i) { Node child; child.id="nested"+std::to_string(i); leaf->children.push_back(child); leaf=&leaf->children.back(); }
    Check(!Validate(copy, errors), "deep hierarchy rejected");
    copy = document;
    for (int i=0;i<4097;++i) { Node child; child.id="many"+std::to_string(i); copy.root.children[0].children.push_back(child); }
    Check(!Validate(copy, errors), "excessive node count rejected");
    Check(!Parse(std::string(16*1024*1024+1,' '),copy,errors), "file size bounded before parse");
    Check(!Load("nonexistent-document.json", copy, errors), "missing file reported");
    Check(!Save("nonexistent-folder/document.json", document, errors), "failed save reported");
    Check(Save("roundtrip.json", document, errors) && Load("roundtrip.json", copy, errors), "atomic file round trip");
    {
        const auto folder = std::filesystem::absolute("configured-screens");
        std::filesystem::create_directories(folder);
        std::filesystem::remove(folder / "relative.json"); std::filesystem::remove("relative.json");
        SetPath(folder.u8string());
        Check(Save("relative.json", document, errors) && std::filesystem::exists(folder / "relative.json") && !std::filesystem::exists("relative.json") && Load("relative.json", copy, errors),
            "relative save resolves against the configured screen folder, matching load");
        SetPath("");
    }
    std::cout << "model: " << failures << " failures\n";
    return failures ? 1 : 0;
}
