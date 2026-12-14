// SPDX-License-Identifier: MIT
#include "ui_document.h"
#include "atomic_file.h"
#include "ui_document_style.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>
namespace UIDocument {
namespace {
std::filesystem::path basePath;
constexpr size_t maxBytes = 16 * 1024 * 1024;
void Error(Diagnostics& errors, const std::string& id, const std::string& field, const std::string& message)
{ errors.push_back({id, field, message}); }
Json WriteNode(const Node& n)
{
    Json j = Json::object();
#define FIELD(f) j[#f] = n.f
    FIELD(id); FIELD(kind); FIELD(label); FIELD(layout); FIELD(sizing); FIELD(anchorX); FIELD(anchorY); FIELD(align);
    FIELD(x); FIELD(y); FIELD(width); FIELD(height); FIELD(minWidth); FIELD(minHeight); FIELD(padding); FIELD(gap);
    FIELD(weight); FIELD(minimum); FIELD(maximum); FIELD(enabled); FIELD(visible); FIELD(movable); FIELD(resizable);
    FIELD(collapsible); FIELD(titleBar); FIELD(closeButton); FIELD(modal); FIELD(scrollable);
    FIELD(binding); FIELD(action); FIELD(target); FIELD(shortcut); FIELD(optionSource); FIELD(atlas); FIELD(region); FIELD(style);
    FIELD(textRole); FIELD(textAlign); FIELD(wrap); FIELD(visibilityBinding);
#undef FIELD
    std::visit([&](const auto& v) { j["value"] = v; }, n.value);
    j["options"] = Json::array();
    for (const auto& o : n.options) j["options"].push_back({{"value",o.value},{"label",o.label}});
    j["children"] = Json::array();
    for (const auto& c : n.children) j["children"].push_back(WriteNode(c));
    return j;
}
Node ReadNode(const Json& j, int depth, size_t& count, Diagnostics& errors)
{
    if (depth > 64 || ++count > 4096) throw std::runtime_error("Document exceeds node/depth limits");
    if (!j.is_object()) throw std::runtime_error("Node must be an object");
    Node n;
    auto read = [&](const char* field, auto& value) {
        if (!j.contains(field)) return;
        try { value = j.at(field).get<std::decay_t<decltype(value)>>(); }
        catch (const std::exception&) { Error(errors, j.value("id",std::string()), field, "Invalid property type"); }
    };
#define FIELD(f) read(#f,n.f)
    FIELD(id); FIELD(kind); FIELD(label); FIELD(layout); FIELD(sizing); FIELD(anchorX); FIELD(anchorY); FIELD(align);
    FIELD(x); FIELD(y); FIELD(width); FIELD(height); FIELD(minWidth); FIELD(minHeight); FIELD(padding); FIELD(gap);
    FIELD(weight); FIELD(minimum); FIELD(maximum); FIELD(enabled); FIELD(visible); FIELD(movable); FIELD(resizable);
    FIELD(collapsible); FIELD(titleBar); FIELD(closeButton); FIELD(modal); FIELD(scrollable);
    FIELD(binding); FIELD(action); FIELD(target); FIELD(shortcut); FIELD(optionSource); FIELD(atlas); FIELD(region); FIELD(style);
    FIELD(textRole); FIELD(textAlign); FIELD(wrap); FIELD(visibilityBinding);
#undef FIELD
    if (j.contains("value")) {
        const auto& v = j.at("value");
        if (v.is_boolean()) n.value = v.get<bool>();
        else if (v.is_number()) n.value = v.get<float>();
        else if (v.is_string()) n.value = v.get<std::string>();
        else Error(errors,n.id,"value","Expected boolean, number or string");
    }else if(n.kind=="slider")n.value=0.f;else if(n.kind=="dropdown"||n.kind=="radio"||n.kind=="menu-radio")n.value=std::string();
    if (j.contains("options")) {
        if (!j.at("options").is_array()) Error(errors,n.id,"options","Expected an array");
        else for (const auto& o : j.at("options")) n.options.push_back({o.at("value").get<std::string>(),o.at("label").get<std::string>()});
    }
    if (j.contains("children")) {
        if (!j.at("children").is_array()) Error(errors,n.id,"children","Expected an array");
        else for (const auto& c : j.at("children")) n.children.push_back(ReadNode(c,depth+1,count,errors));
    }
    return n;
}
bool Choice(const std::string& s, std::initializer_list<const char*> choices)
{ for (auto c : choices) if (s == c) return true; return false; }
}
const std::vector<std::string>& Kinds()
{
    static const std::vector<std::string> kinds = {"root","window","panel","row","column","label","button","checkbox","slider","dropdown","tabs","tab","separator","image","radio","menubar","menu","command","toggle","menu-radio","menu-separator"};
    return kinds;
}
Node* Find(Node& root, const std::string& id)
{ if (root.id == id) return &root; for (auto& c : root.children) if (auto* found = Find(c,id)) return found; return nullptr; }
const Node* Find(const Node& root, const std::string& id)
{ if (root.id == id) return &root; for (const auto& c : root.children) if (auto* found = Find(c,id)) return found; return nullptr; }
void SetPath(const std::string& path) { basePath = std::filesystem::u8path(path); }
bool Validate(const Document& document, Diagnostics& errors)
{
    errors.clear();
    if (document.version != 1) Error(errors,"","version","Unsupported document version");
    if (!std::isfinite(document.canvas.x) || !std::isfinite(document.canvas.y) || document.canvas.x < 64 || document.canvas.y < 64 || document.canvas.x > 16384 || document.canvas.y > 16384)
        Error(errors,"","canvas","Canvas dimensions must be between 64 and 16384");
    if (document.root.kind != "root") Error(errors,document.root.id,"kind","Document requires a root node");
    if (!document.style.is_object()) Error(errors,"","style","Expected an object");
    auto style=[&](const Json& overrides,const std::string& id){if(!overrides.is_object())return;ScreenTheme test;Diagnostics invalid;if(!ApplyStyle(test,overrides,&invalid))for(auto& item:invalid){item.node=id;errors.push_back(std::move(item));}};
    style(document.style,document.root.id);
    std::set<std::string> ids, windows;
    size_t count = 0;
    std::function<void(const Node&,int,const std::string&)> visit = [&](const Node& n,int depth,const std::string& parent) {
        if (depth > 64 || ++count > 4096) { Error(errors,n.id,"children","Node/depth limit exceeded"); return; }
        if (n.id.empty() || n.id.size() > 256 || !ids.insert(n.id).second) Error(errors,n.id,"id","IDs must be nonempty and unique (up to 256 bytes)");
        if (std::find(Kinds().begin(),Kinds().end(),n.kind) == Kinds().end()) Error(errors,n.id,"kind","Unknown node kind");
        if ((n.kind == "window" && parent != "root") || (parent == "root" && n.kind != "window") || (n.kind == "tab" && parent != "tabs") || (parent == "tabs" && n.kind != "tab")) Error(errors,n.id,"kind","Invalid node hierarchy");
        if ((n.kind == "menu" && parent != "menubar" && parent != "menu") || ((n.kind == "command" || n.kind == "toggle" || n.kind == "menu-radio" || n.kind == "menu-separator") && parent != "menu")) Error(errors,n.id,"kind","Menu item requires a menu parent");
        if(!Choice(n.kind,{"root","window","panel","row","column","tabs","tab","menubar","menu"})&&!n.children.empty())Error(errors,n.id,"children","Leaf widgets cannot contain children");
        if(parent=="menubar"&&n.kind!="menu")Error(errors,n.id,"kind","Menu bar children must be menus");
        if(parent=="menu"&&!Choice(n.kind,{"menu","command","toggle","menu-radio","menu-separator"}))Error(errors,n.id,"kind","Invalid menu child");
        if (n.kind == "window") windows.insert(n.id);
        for (float f : {n.x,n.y,n.width,n.height,n.minWidth,n.minHeight,n.padding,n.gap,n.weight,n.minimum,n.maximum})
            if (!std::isfinite(f) || std::abs(f) > 65536) { Error(errors,n.id,"geometry","Nonfinite or excessive numeric value"); break; }
        if (n.width < 0 || n.height < 0 || n.minWidth < 0 || n.minHeight < 0 || n.padding < 0 || n.gap < 0 || n.weight < 0 || n.minimum > n.maximum) Error(errors,n.id,"geometry","Invalid size, spacing, weight or range");
        if (!Choice(n.layout,{"free","row","column"}) || !Choice(n.sizing,{"fixed","content","fill"}) || !Choice(n.anchorX,{"start","end","center","stretch"}) || !Choice(n.anchorY,{"start","end","center","stretch"}) || !Choice(n.align,{"start","center","end","stretch"})) Error(errors,n.id,"layout","Unknown layout, sizing, alignment or anchor mode");
        if (!n.style.is_object()) Error(errors,n.id,"style","Expected an object");
        style(n.style,n.id);
        if(!Choice(n.textRole,{"body","title","debug"})||!Choice(n.textAlign,{"left","center","right"}))Error(errors,n.id,"text","Unknown text role or alignment");
        if (auto f = std::get_if<float>(&n.value); f && !std::isfinite(*f)) Error(errors,n.id,"value","Value must be finite");
        if((n.kind=="slider"&&!std::holds_alternative<float>(n.value))||((n.kind=="checkbox"||n.kind=="toggle")&&!std::holds_alternative<bool>(n.value))||((n.kind=="dropdown"||n.kind=="radio"||n.kind=="menu-radio")&&!std::holds_alternative<std::string>(n.value)))Error(errors,n.id,"value","Default value type does not match control kind");
        std::set<std::string> options;
        for (const auto& o : n.options) if (!options.insert(o.value).second) Error(errors,n.id,"options","Option values must be unique");
        for (const auto& c : n.children) visit(c,depth+1,n.kind);
    };
    visit(document.root,0,"");
    std::function<void(const Node&)> targets = [&](const Node& n) {
        if (!n.target.empty() && !windows.count(n.target)) Error(errors,n.id,"target","Target window does not exist");
        for (const auto& c : n.children) targets(c);
    };
    targets(document.root);
    return errors.empty();
}
bool Parse(const std::string& source, Document& out, Diagnostics& errors)
{
    errors.clear();
    if (source.size() > maxBytes) { Error(errors,"","file","File exceeds 16 MiB limit"); return false; }
    try {
        // Reject excessive JSON nesting before recursive node conversion.
        int depth = 0; bool excessive = false;
        auto j = Json::parse(source, [&](int,Json::parse_event_t event,Json&) {
            if (event == Json::parse_event_t::object_start || event == Json::parse_event_t::array_start) { if (++depth > 140) excessive = true; }
            if (event == Json::parse_event_t::object_end || event == Json::parse_event_t::array_end) --depth;
            if (excessive) throw std::runtime_error("JSON nesting limit exceeded");
            return true;
        });
        if(!j.at("version").is_number_integer())throw std::runtime_error("version must be an integer");
        if(j.contains("colorEncoding")&&j.at("colorEncoding")!="srgb")throw std::runtime_error("Only srgb color encoding is supported");
        Document candidate; candidate.version = j.at("version").get<int>();
        if (j.contains("canvas")) { auto c = j.at("canvas").get<std::vector<float>>(); if (c.size()!=2) throw std::runtime_error("canvas requires two dimensions"); candidate.canvas = Vec2(c[0],c[1]); }
        candidate.theme = j.value("theme",std::string("kenney"));
        candidate.style = j.value("style",Json::object());
        size_t count = 0; candidate.root = ReadNode(j.at("root"),0,count,errors);
        if (!errors.empty()) return false;
        if (!Validate(candidate,errors)) return false;
        out = std::move(candidate); return true;
    } catch (const std::exception& e) { Error(errors,"","file",e.what()); return false; }
}
std::string Serialize(const Document& d)
{ return Json{{"version",d.version},{"canvas",{d.canvas.x,d.canvas.y}},{"theme",d.theme},{"style",d.style},{"colorEncoding","srgb"},{"root",WriteNode(d.root)}}.dump(2) + "\n"; }
bool Load(const std::filesystem::path& path, Document& out, Diagnostics& errors)
{
    auto file = path.is_absolute() ? path : basePath / path;
    std::error_code ec;
    auto length = std::filesystem::file_size(file,ec);
    if (ec || length > maxBytes) { errors = {{"",file.u8string(),"Cannot read document or file exceeds 16 MiB"}}; return false; }
    std::ifstream input(file,std::ios::binary); std::ostringstream contents; contents << input.rdbuf();
    if (!input || !Parse(contents.str(),out,errors)) { if (errors.empty()) errors = {{"",file.u8string(),"Read failed"}}; return false; }
    return true;
}
bool Save(const std::filesystem::path& path, const Document& d, Diagnostics& errors)
{
    if (!Validate(d,errors)) return false;
    // Relative paths resolve exactly as Load resolves them.
    auto file = path.is_absolute() ? path : basePath / path;
    std::string error;
    if (!AtomicFile::Write(file,Serialize(d),error)) { errors = {{"",file.u8string(),error}}; return false; }
    return true;
}
}
