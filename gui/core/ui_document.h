// SPDX-License-Identifier: MIT
#pragma once
#include "rect2d.h"
#include "json.hpp"
#include <filesystem>
#include <string>
#include <variant>
#include <vector>

// Authored coordinates are logical pixels, origin top-left, Y down.
namespace UIDocument {
using Value = std::variant<bool, float, std::string>;
using Json = nlohmann::json;
struct Diagnostic { std::string node, property, message; bool warning = false; };
using Diagnostics = std::vector<Diagnostic>;
struct Option { std::string value, label; };
struct Node {
    std::string id, kind = "panel", label;
    std::string layout = "free", sizing = "fixed", anchorX = "start", anchorY = "start", align = "stretch";
    float x = 0, y = 0, width = 200, height = 36, minWidth = 0, minHeight = 0;
    float padding = 8, gap = 8, weight = 1, minimum = 0, maximum = 100;
    bool enabled = true, visible = true, movable = false, resizable = false;
    bool collapsible = false, titleBar = true, closeButton = true, modal = false, scrollable = false;
    std::string binding, action, target, shortcut, optionSource, atlas, region;
    std::string textRole = "body", textAlign = "left", visibilityBinding;
    bool wrap = false;
    Value value = false;
    Json style = Json::object();
    std::vector<Option> options;
    std::vector<Node> children;
};
struct Document {
    int version = 1;
    Vec2 canvas = Vec2(1920, 1080);
    std::string theme = "kenney";
    Json style = Json::object();
    Node root;
    Document() { root.id = "root"; root.kind = "root"; root.width = 1920; root.height = 1080; }
};
bool Parse(const std::string&, Document&, Diagnostics&);
std::string Serialize(const Document&);
bool Validate(const Document&, Diagnostics&);
bool Load(const std::filesystem::path&, Document&, Diagnostics&);
bool Save(const std::filesystem::path&, const Document&, Diagnostics&);
void SetPath(const std::string&);
Node* Find(Node&, const std::string&);
const Node* Find(const Node&, const std::string&);
const std::vector<std::string>& Kinds();
}
