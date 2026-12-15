// SPDX-License-Identifier: MIT
// ui_skin_file.cpp
//
// Skin files: load, inherit, register atlases, save, reload. See ui_skin_file.h
// for the format and the rules (start-up order, atlas paths, reload).
//
// ASCII-only comments.
#include "ui_skin_file.h"
#include "ui_theme_fields.h"
#include "ui_atlas_cache.h"
#include "atomic_file.h"
#include "sys_log.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <set>

namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace {

// One atlas a skin asks for. image and regions are absolute, normalised, with '/'.
struct AtlasDef
{
    std::string name, image, regions;
    bool nearest = false;
};

// What one skin file says, after it has been read and checked on its own.
struct SkinData
{
    std::string display;   // the path as given by the caller, for messages
    std::string key;       // absolute, normalised path: identifies the file
    std::string name, base = "default";
    std::vector<AtlasDef> atlases;
    Json style = Json::object();
};

struct LoadedSkin
{
    SkinData data;
    ScreenTheme theme;
    fs::file_time_type time;   // modification time of the file when it was last read
};

// Which skin file owns an atlas name (and what it asked for), so that two skins
// can share an atlas and a clash is caught.
struct AtlasOwner
{
    AtlasDef def;
    std::string key, display;
    bool queued = false;   // waiting for a texture backend
};

struct Pending
{
    AtlasDef def;
    std::string key, display;
};

// Holds the atlas cache's global path prefix at "" while it lives and puts it back
// when it goes out of scope, on every way out (a return, an exception from the
// texture backend). The cache prepends the prefix to both paths of an atlas; the
// paths of a skin are absolute.
struct AtlasPathGuard
{
    std::string prefix;
    AtlasPathGuard() : prefix(UIAtlas_GetPath()) { UIAtlas_SetPath(""); }
    ~AtlasPathGuard() { UIAtlas_SetPath(prefix); }
    AtlasPathGuard(const AtlasPathGuard&) = delete;
    AtlasPathGuard& operator=(const AtlasPathGuard&) = delete;
};

std::map<std::string, LoadedSkin>& Skins() { static std::map<std::string, LoadedSkin> m; return m; }
std::map<std::string, AtlasOwner>& Owners() { static std::map<std::string, AtlasOwner> m; return m; }
std::vector<Pending>& PendingList() { static std::vector<Pending> v; return v; }

void Report(UISkinMessages* out, bool error, const std::string& file, const std::string& field, const std::string& text)
{
    if (error)
        LOG_ERROR("UISkin: %s%s%s: %s", file.c_str(), field.empty() ? "" : " ", field.c_str(), text.c_str());
    else
        LOG_WARN("UISkin: %s%s%s: %s", file.c_str(), field.empty() ? "" : " ", field.c_str(), text.c_str());
    if (out)
    {
        UISkinMessage m;
        m.error = error;
        m.file = file;
        m.field = field;
        m.text = text;
        out->push_back(std::move(m));
    }
}

std::string KeyOf(const std::string& path)
{
    std::error_code ec;
    const fs::path absolute = fs::absolute(fs::path(path), ec);
    return (ec ? fs::path(path) : absolute).lexically_normal().generic_string();
}

bool EndsWith(const std::string& s, const std::string& tail)
{
    return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

bool SameAtlas(const AtlasDef& a, const AtlasDef& b)
{
    return a.image == b.image && a.regions == b.regions && a.nearest == b.nearest;
}

// ---- Reading one file ------------------------------------------------------

bool ParseFile(const std::string& openPath, const std::string& display, SkinData& d, fs::file_time_type& time,
               UISkinMessages* out)
{
    std::error_code ec;
    time = fs::last_write_time(fs::path(openPath), ec);
    std::ifstream in(fs::path(openPath), std::ios::binary);
    if (!in)
    {
        Report(out, true, display, "", "cannot open the file");
        return false;
    }
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

    Json j;
    try
    {
        j = Json::parse(text, nullptr, true, true);
    }
    catch (const Json::exception& e)
    {
        Report(out, true, display, "", std::string("invalid JSON: ") + e.what());
        return false;
    }
    if (!j.is_object())
    {
        Report(out, true, display, "", "the file must hold one JSON object");
        return false;
    }

    d = SkinData();
    d.display = display;
    d.key = KeyOf(openPath);
    int errors = 0;
    auto fail = [&](const std::string& field, const std::string& message)
    {
        ++errors;
        Report(out, true, display, field, message);
    };

    static const std::set<std::string> known = { "skin", "name", "base", "atlases", "style" };
    for (auto it = j.begin(); it != j.end(); ++it)
        if (!known.count(it.key()))
            fail(it.key(), "unknown top-level key (the keys are skin, name, base, atlases and style)");

    if (!j.contains("skin"))
        fail("skin", "missing: the format version (1) is required");
    else if (!(j["skin"].is_number_integer() && j["skin"].get<long long>() == 1))
        fail("skin", "unsupported skin format version (this program reads version 1)");

    if (!j.contains("name"))
        fail("name", "missing: every skin needs a name");
    else if (!j["name"].is_string() || j["name"].get<std::string>().empty())
        fail("name", "must be a non-empty string");
    else
        d.name = j["name"].get<std::string>();

    if (j.contains("base"))
    {
        if (!j["base"].is_string() || j["base"].get<std::string>().empty())
            fail("base", "must be a non-empty string");
        else
            d.base = j["base"].get<std::string>();
    }

    if (j.contains("atlases"))
    {
        const Json& list = j["atlases"];
        if (!list.is_array())
            fail("atlases", "must be an array");
        else
        {
            const fs::path folder = fs::path(d.key).parent_path();
            std::set<std::string> names;
            for (size_t i = 0; i < list.size(); ++i)
            {
                const std::string at = "atlases[" + std::to_string(i) + "]";
                const Json& entry = list[i];
                if (!entry.is_object())
                {
                    fail(at, "must be an object");
                    continue;
                }
                static const std::set<std::string> atlasKeys = { "name", "image", "regions", "filter" };
                for (auto it = entry.begin(); it != entry.end(); ++it)
                    if (!atlasKeys.count(it.key()))
                        fail(at + "." + it.key(), "unknown atlas key (the keys are name, image, regions and filter)");
                AtlasDef def;
                const char* required[3] = { "name", "image", "regions" };
                bool complete = true;
                for (int k = 0; k < 3; ++k)
                {
                    if (!entry.contains(required[k]) || !entry[required[k]].is_string() ||
                        entry[required[k]].get<std::string>().empty())
                    {
                        fail(at + "." + required[k], "required, a non-empty string");
                        complete = false;
                    }
                }
                if (entry.contains("filter"))
                {
                    const Json& filter = entry["filter"];
                    if (filter.is_string() && filter.get<std::string>() == "nearest") def.nearest = true;
                    else if (!(filter.is_string() && filter.get<std::string>() == "linear"))
                        fail(at + ".filter", "must be \"linear\" or \"nearest\"");
                }
                if (!complete) continue;
                def.name = entry["name"].get<std::string>();
                if (!names.insert(def.name).second)
                {
                    fail(at + ".name", "atlas name '" + def.name + "' is used twice in this file");
                    continue;
                }
                def.image = (folder / fs::path(entry["image"].get<std::string>())).lexically_normal().generic_string();
                def.regions = (folder / fs::path(entry["regions"].get<std::string>())).lexically_normal().generic_string();
                d.atlases.push_back(def);
            }
        }
    }

    if (j.contains("style"))
    {
        d.style = j["style"];
        // Field names, types and ranges do not depend on the base: check them on a scratch theme.
        ScreenTheme scratch = MakeDefaultScreenTheme();
        std::vector<UIThemeFieldError> fieldErrors;
        if (!UIThemeFields_Apply(scratch, d.style, &fieldErrors))
            for (const auto& e : fieldErrors) fail(e.field, e.message);
    }
    return errors == 0;
}

// ---- Registering one skin ----------------------------------------------------

enum class AtlasResult { Registered, Left, Queued, Failed };

AtlasResult RegisterAtlas(const AtlasDef& def, const std::string& key, const std::string& display, UISkinMessages* out,
                          bool allowQueue)
{
    auto& owners = Owners();
    const auto owner = owners.find(def.name);
    const bool live = UIAtlas_IsRegistered(def.name);
    if (owner == owners.end() && live)
    {
        Report(out, false, display, "atlases", "atlas '" + def.name +
               "' is already registered by the program, not by a skin; the skin's files for it are not loaded");
        return AtlasResult::Left;
    }
    if (owner != owners.end() && SameAtlas(owner->second.def, def) && (live || owner->second.queued))
        return AtlasResult::Left;

    std::error_code ec;
    if (!fs::exists(fs::path(def.image), ec))
    {
        Report(out, false, display, "atlases", "atlas '" + def.name + "': image file not found: " + def.image);
        return AtlasResult::Failed;
    }
    if (!fs::exists(fs::path(def.regions), ec))
    {
        Report(out, false, display, "atlases", "atlas '" + def.name + "': regions file not found: " + def.regions);
        return AtlasResult::Failed;
    }

    if (!UIAtlas_HasTextureBackend())
    {
        if (!allowQueue) return AtlasResult::Failed;
        auto& queue = PendingList();
        queue.erase(std::remove_if(queue.begin(), queue.end(), [&](const Pending& p) { return p.def.name == def.name; }), queue.end());
        queue.push_back({ def, key, display });
        AtlasOwner entry;
        entry.def = def;
        entry.key = key;
        entry.display = display;
        entry.queued = true;
        owners[def.name] = entry;
        return AtlasResult::Queued;
    }

    bool ok = false;
    {
        AtlasPathGuard guard;
        ok = UIAtlas_Register(def.name, def.image, def.regions, def.nearest ? UIATLAS_FILTER_NEAREST : UIATLAS_FILTER_LINEAR);
    }
    if (!ok)
    {
        Report(out, false, display, "atlases", "atlas '" + def.name + "' could not be registered (see the log)");
        owners.erase(def.name);
        return AtlasResult::Failed;
    }
    AtlasOwner entry;
    entry.def = def;
    entry.key = key;
    entry.display = display;
    owners[def.name] = entry;
    return AtlasResult::Registered;
}

// Warns for every enabled skin slot whose atlas or region is missing. Slots whose
// atlas failed to load (already reported) or is still queued are skipped. When
// `only` is given, only slots that use one of those atlases are checked.
void CheckSlots(const LoadedSkin& skin, const std::set<std::string>* only, const std::set<std::string>& failed,
                UISkinMessages* out)
{
    for (const auto& field : UIThemeFields())
    {
        if (!EndsWith(field.name, ".enabled") || field.type != "bool") continue;
        if (!field.read(skin.theme).get<bool>()) continue;
        const std::string slot = field.name.substr(0, field.name.size() - 8);
        auto text = [&](const char* suffix)
        {
            const UIThemeField* f = UIThemeField_Find(slot + suffix);
            return f ? f->read(skin.theme).get<std::string>() : std::string();
        };
        const std::string atlas = text(".atlas");
        if (atlas.empty())
        {
            if (!only) Report(out, false, skin.data.display, slot + ".atlas", "slot '" + slot + "' is enabled but names no atlas");
            continue;
        }
        if (only && !only->count(atlas)) continue;
        if (failed.count(atlas)) continue;
        const auto owner = Owners().find(atlas);
        const bool live = UIAtlas_IsRegistered(atlas);
        if (!live && owner != Owners().end() && owner->second.queued) continue;
        if (!live)
        {
            Report(out, false, skin.data.display, slot + ".atlas", "slot '" + slot + "': atlas '" + atlas + "' is not registered");
            continue;
        }
        for (const char* suffix : { ".region", ".hoverRegion", ".pressedRegion", ".selectedRegion" })
        {
            const std::string region = text(suffix);
            UIAtlasRegion found;
            if (!region.empty() && !UIAtlas_FindRegion(atlas, region, found))
                Report(out, false, skin.data.display, slot + suffix,
                       "slot '" + slot + "': atlas '" + atlas + "' has no region '" + region + "'");
        }
    }
}

int Depth(const std::string& name)
{
    int depth = 0;
    std::string cur = name;
    for (int guard = 0; guard < 256; ++guard)
    {
        const auto it = Skins().find(cur);
        if (it == Skins().end()) break;
        ++depth;
        cur = it->second.data.base;
    }
    return depth;
}

bool BaseAvailable(const std::string& base)
{
    return base == "default" || ScreenTheme_IsRegistered(base);
}

bool CheckName(const SkinData& d, UISkinMessages* out)
{
    const auto loaded = Skins().find(d.name);
    if (loaded == Skins().end())
    {
        if (ScreenTheme_IsRegistered(d.name))
        {
            Report(out, true, d.display, "name", "the name '" + d.name + "' belongs to a built-in theme");
            return false;
        }
        return true;
    }
    if (loaded->second.data.key != d.key)
    {
        Report(out, true, d.display, "name", "a skin named '" + d.name + "' is already loaded from " + loaded->second.data.display);
        return false;
    }
    return true;
}

bool ResolveBase(const SkinData& d, ScreenTheme& base, UISkinMessages* out)
{
    if (d.base == d.name)
    {
        Report(out, true, d.display, "base", "skin '" + d.name + "' names itself as its base");
        return false;
    }
    if (!BaseAvailable(d.base))
    {
        Report(out, true, d.display, "base", "base skin '" + d.base + "' of skin '" + d.name + "' is not loaded");
        return false;
    }
    std::string chain = d.name + " -> " + d.base;
    std::string cur = d.base;
    for (int guard = 0; guard < 256; ++guard)
    {
        const auto it = Skins().find(cur);
        if (it == Skins().end()) break;
        cur = it->second.data.base;
        chain += " -> " + cur;
        if (cur == d.name)
        {
            Report(out, true, d.display, "base", "skins form a cycle of bases: " + chain);
            return false;
        }
    }
    base = (d.base == "default" && !ScreenTheme_IsRegistered("default")) ? MakeDefaultScreenTheme() : MakeScreenThemeByName(d.base);
    return true;
}

bool CheckAtlases(const SkinData& d, UISkinMessages* out)
{
    for (const auto& def : d.atlases)
    {
        const auto owner = Owners().find(def.name);
        if (owner == Owners().end()) continue;
        if (!UIAtlas_IsRegistered(def.name) && !owner->second.queued) continue;
        if (owner->second.key == d.key || SameAtlas(owner->second.def, def)) continue;
        Report(out, true, d.display, "atlases", "atlas '" + def.name + "' is already registered by " + owner->second.display +
               " with other files (" + owner->second.def.image + ", " + owner->second.def.regions + ")");
        return false;
    }
    return true;
}

// Checks a read skin against the registry and registers it. Nothing changes on false.
bool Install(const SkinData& d, fs::file_time_type time, UISkinMessages* out)
{
    if (!CheckName(d, out)) return false;
    ScreenTheme theme;
    if (!ResolveBase(d, theme, out)) return false;
    if (!CheckAtlases(d, out)) return false;
    std::vector<UIThemeFieldError> errors;
    if (!UIThemeFields_Apply(theme, d.style, &errors))
    {
        for (const auto& e : errors) Report(out, true, d.display, e.field, e.message);
        return false;
    }
    theme.name = d.name;

    std::set<std::string> failed;
    bool queued = false;
    for (const auto& def : d.atlases)
    {
        const AtlasResult r = RegisterAtlas(def, d.key, d.display, out, true);
        if (r == AtlasResult::Failed) failed.insert(def.name);
        if (r == AtlasResult::Queued) queued = true;
    }
    if (queued)
        Report(out, false, d.display, "atlases", "no texture backend is installed; the atlases of this skin are queued and "
               "register at the next load call made with a backend, or at UISkin_RegisterPendingAtlases");

    RegisterScreenThemeValue(theme);
    LoadedSkin& slot = Skins()[d.name];
    slot.data = d;
    slot.theme = theme;
    slot.time = time;
    CheckSlots(slot, nullptr, failed, out);
    return true;
}

int RegisterPending(UISkinMessages* out)
{
    if (!UIAtlas_HasTextureBackend() || PendingList().empty()) return 0;
    const std::vector<Pending> queue = PendingList();
    PendingList().clear();
    int count = 0;
    std::set<std::string> registered;
    for (const auto& p : queue)
    {
        const auto owner = Owners().find(p.def.name);
        if (owner != Owners().end()) owner->second.queued = false;
        if (RegisterAtlas(p.def, p.key, p.display, out, false) == AtlasResult::Registered)
        {
            ++count;
            registered.insert(p.def.name);
        }
    }
    if (!registered.empty())
        for (const auto& kv : Skins())
            CheckSlots(kv.second, &registered, {}, out);
    return count;
}

// After the skins in `reloaded` were installed from new contents (a reload, or a load of a
// file that was already loaded): every skin based on one of them is rebuilt from its own
// last good contents, bases first (`reloaded` grows as they are rebuilt), and the active
// theme is re-activated when it is among them.
void RebuildDependents(std::set<std::string>& reloaded, UISkinMessages* out)
{
    auto& skins = Skins();
    std::vector<std::string> all;
    for (const auto& kv : skins) all.push_back(kv.first);
    std::stable_sort(all.begin(), all.end(), [](const std::string& a, const std::string& b) { return Depth(a) < Depth(b); });
    for (const auto& name : all)
    {
        if (reloaded.count(name)) continue;
        const LoadedSkin copy = skins[name];
        if (!reloaded.count(copy.data.base)) continue;
        if (Install(copy.data, copy.time, out)) reloaded.insert(name);
    }
    if (reloaded.count(g_screenTheme.name)) SetActiveScreenTheme(g_screenTheme.name);
}

// ---- Writing --------------------------------------------------------------------

// The fewest digits (up to 9 significant) that read back as the same float.
std::string FloatText(double value)
{
    const float f = static_cast<float>(value);
    char buffer[48];
    for (int digits = 1; digits <= 9; ++digits)
    {
        std::snprintf(buffer, sizeof buffer, "%.*g", digits, static_cast<double>(f));
        if (static_cast<float>(std::strtod(buffer, nullptr)) == f) break;
    }
    return buffer;
}

std::string Quote(const std::string& s)
{
    return Json(s).dump(-1, ' ', false, Json::error_handler_t::replace);
}

std::string ValueText(const Json& v)
{
    if (v.is_array())
    {
        std::string text = "[";
        for (size_t i = 0; i < v.size(); ++i) text += (i ? "," : "") + ValueText(v[i]);
        return text + "]";
    }
    if (v.is_number_float()) return FloatText(v.get<double>());
    if (v.is_string()) return Quote(v.get<std::string>());
    return v.dump();
}

} // namespace

// ---- Public API ------------------------------------------------------------------

bool UISkin_LoadFile(const std::string& path, UISkinMessages* messages)
{
    RegisterPending(messages);
    SkinData d;
    fs::file_time_type time;
    if (!ParseFile(path, path, d, time, messages)) return false;
    // A file that is already loaded is a reload: skins based on it are rebuilt and the
    // active theme is re-activated when it is affected.
    const bool replacing = Skins().count(d.name) != 0;
    if (!Install(d, time, messages)) return false;
    if (replacing)
    {
        std::set<std::string> reloaded = { d.name };
        RebuildDependents(reloaded, messages);
    }
    return true;
}

int UISkin_RegisterPendingAtlases(UISkinMessages* messages)
{
    return RegisterPending(messages);
}

int UISkin_LoadFolder(const std::string& folder, UISkinMessages* messages)
{
    RegisterPending(messages);
    std::error_code ec;
    std::vector<fs::path> files;
    fs::directory_iterator it(fs::path(folder), ec), end;
    if (ec)
    {
        Report(messages, true, folder, "", "cannot read the folder");
        return 0;
    }
    for (; it != end; it.increment(ec))
    {
        std::error_code regular;
        if (ec) break;
        if (it->is_regular_file(regular) && EndsWith(it->path().filename().generic_string(), ".skin.json"))
            files.push_back(it->path());
    }
    std::sort(files.begin(), files.end());

    struct Item
    {
        SkinData d;
        fs::file_time_type time;
        int state = 0;   // 0 new, 1 on the stack, 2 done
        bool ok = false, forced = false;
    };
    std::vector<Item> items;
    std::map<std::string, int> index;
    for (const auto& file : files)
    {
        Item item;
        if (!ParseFile(file.string(), file.string(), item.d, item.time, messages)) continue;
        const auto dup = index.find(item.d.name);
        if (dup != index.end())
        {
            Report(messages, true, item.d.display, "name", "the skin name '" + item.d.name + "' is also used by " + items[dup->second].d.display);
            continue;
        }
        index[item.d.name] = static_cast<int>(items.size());
        items.push_back(std::move(item));
    }

    std::vector<int> stack;
    std::set<std::string> replaced;   // skins of this folder that were already loaded: handled as a reload
    std::function<bool(int)> visit = [&](int i) -> bool
    {
        if (items[i].state == 2) return items[i].ok;
        items[i].state = 1;
        stack.push_back(i);
        bool ok = true;
        const std::string base = items[i].d.base;
        const auto found = index.find(base);
        if (base != items[i].d.name && found != index.end())
        {
            const int j = found->second;
            if (items[j].state == 1)
            {
                const auto from = std::find(stack.begin(), stack.end(), j);
                std::string chain;
                for (auto p = from; p != stack.end(); ++p) chain += items[*p].d.name + " -> ";
                chain += items[j].d.name;
                for (auto p = from; p != stack.end(); ++p)
                {
                    items[*p].forced = true;
                    Report(messages, true, items[*p].d.display, "base", "skins form a cycle of bases: " + chain);
                }
                ok = false;
            }
            else if (!visit(j))
            {
                ok = false;
                if (!items[i].forced)
                    Report(messages, true, items[i].d.display, "base", "base skin '" + base + "' of skin '" + items[i].d.name + "' could not be loaded");
            }
        }
        if (ok)
        {
            const bool replacing = Skins().count(items[i].d.name) != 0;
            ok = Install(items[i].d, items[i].time, messages);
            if (ok && replacing) replaced.insert(items[i].d.name);
        }
        stack.pop_back();
        items[i].state = 2;
        items[i].ok = ok;
        return ok;
    };

    int count = 0;
    for (size_t i = 0; i < items.size(); ++i)
        if (visit(static_cast<int>(i))) ++count;
    if (!replaced.empty()) RebuildDependents(replaced, messages);
    return count;
}

bool UISkin_SaveFile(const std::string& path, const ScreenTheme& theme, const std::string& baseName,
                     const std::vector<UISkinAtlasRef>& atlases, std::string* error)
{
    auto refuse = [&](const std::string& why)
    {
        if (error) *error = why;
        return false;
    };
    if (theme.name.empty()) return refuse("the theme has no name");
    if (theme.name == baseName) return refuse("a skin cannot be its own base: give the theme a name other than '" + baseName + "'");
    if (!BaseAvailable(baseName)) return refuse("base theme '" + baseName + "' is not registered");
    for (const auto& a : atlases)
        if (a.name.empty() || a.image.empty() || a.regions.empty())
            return refuse("every atlas needs a name, an image and a regions file");
    {
        std::set<std::string> atlasNames;
        for (const auto& a : atlases)
            if (!atlasNames.insert(a.name).second)
                return refuse("atlas name '" + a.name + "' is used twice");
    }
    {
        // The loader's own checks, on a stand-in for the file that would be written: the
        // name rule (CheckName) and the base chain (ResolveBase).
        SkinData probe;
        probe.display = path;
        probe.key = KeyOf(path);
        probe.name = theme.name;
        probe.base = baseName;
        UISkinMessages found;
        ScreenTheme scratch;
        if (!CheckName(probe, &found) || !ResolveBase(probe, scratch, &found))
            return refuse("cannot save '" + theme.name + "': " + (found.empty() ? std::string("the loader would refuse it") : found.back().text));
    }

    const ScreenTheme base = (baseName == "default" && !ScreenTheme_IsRegistered("default")) ? MakeDefaultScreenTheme()
                                                                                              : MakeScreenThemeByName(baseName);
    const Json style = UIThemeFields_Diff(theme, base);

    // A number that is not finite has no text in a file.
    std::function<bool(const Json&)> finite = [&](const Json& v)
    {
        if (v.is_array())
        {
            for (const auto& item : v) if (!finite(item)) return false;
            return true;
        }
        return !v.is_number_float() || std::isfinite(v.get<double>());
    };
    for (auto it = style.begin(); it != style.end(); ++it)
        if (!finite(it.value()))
            return refuse("cannot save '" + theme.name + "': field '" + it.key() + "' holds a number that is not finite");

    std::string text = "{\n  \"skin\": 1,\n  \"name\": " + Quote(theme.name) + ",\n  \"base\": " + Quote(baseName) + ",\n";
    if (!atlases.empty())
    {
        text += "  \"atlases\": [\n";
        for (size_t i = 0; i < atlases.size(); ++i)
        {
            const auto& a = atlases[i];
            text += "    { \"name\": " + Quote(a.name) + ", \"image\": " + Quote(a.image) + ", \"regions\": " + Quote(a.regions);
            if (a.nearest) text += ", \"filter\": \"nearest\"";
            text += i + 1 < atlases.size() ? " },\n" : " }\n";
        }
        text += "  ],\n";
    }
    text += "  \"style\": {";
    bool first = true;
    for (auto it = style.begin(); it != style.end(); ++it)
    {
        text += std::string(first ? "\n" : ",\n") + "    " + Quote(it.key()) + ": " + ValueText(it.value());
        first = false;
    }
    text += first ? "}\n}\n" : "\n  }\n}\n";

    // Check what was built before anything is written: read the text back the way a load
    // does, apply it to the base, and require every member of the theme to come back.
    // Whatever a file cannot express (a number outside its field's range, a colour
    // channel outside 0..1, a member without a field) is refused here, naming it.
    {
        Json reread;
        try
        {
            reread = Json::parse(text, nullptr, true, true);
        }
        catch (const Json::exception& e)
        {
            return refuse("cannot save '" + theme.name + "': the file text would not read back (" + e.what() + ")");
        }
        ScreenTheme reloaded = base;
        std::vector<UIThemeFieldError> errors;
        if (!UIThemeFields_Apply(reloaded, reread["style"], &errors))
        {
            const UIThemeFieldError& e = errors.front();
            return refuse("cannot save '" + theme.name + "': field '" + e.field + "' holds a value a skin file cannot hold (" + e.message +
                          "; numbers must be inside the field's range, colour channels 0..1)");
        }
        const std::string difference = ScreenTheme_FirstDifference(reloaded, theme, 1e-6f);
        if (!difference.empty())
            return refuse("cannot save '" + theme.name + "': member '" + difference + "' would not come back from the file");
    }

    std::error_code ec;
    const fs::path destination(path);
    if (destination.has_parent_path()) fs::create_directories(destination.parent_path(), ec);
    std::string why;
    if (!AtomicFile::Write(destination, text, why)) return refuse("cannot write '" + path + "': " + why);
    if (error) error->clear();
    return true;
}

int UISkin_ReloadChanged(UISkinMessages* messages)
{
    RegisterPending(messages);
    auto& skins = Skins();

    std::vector<std::string> changed;
    for (const auto& kv : skins)
    {
        std::error_code ec;
        const fs::file_time_type t = fs::last_write_time(fs::path(kv.second.data.key), ec);
        if (!ec && t != kv.second.time) changed.push_back(kv.first);
    }
    if (changed.empty()) return 0;
    std::stable_sort(changed.begin(), changed.end(), [](const std::string& a, const std::string& b) { return Depth(a) < Depth(b); });

    std::set<std::string> reloaded;
    for (const auto& name : changed)
    {
        const std::string key = skins[name].data.key, display = skins[name].data.display;
        SkinData d;
        fs::file_time_type time;
        const bool read = ParseFile(key, display, d, time, messages);
        skins[name].time = time;   // an error is reported once, not at every call
        if (!read) continue;
        if (d.name != name)
        {
            Report(messages, true, display, "name", "a reloaded file cannot change the skin's name (it was '" + name + "', it is '" + d.name + "')");
            continue;
        }
        if (Install(d, time, messages)) reloaded.insert(name);
    }

    RebuildDependents(reloaded, messages);
    return static_cast<int>(reloaded.size());
}

bool UISkin_Info(const std::string& name, UISkinInfo& out)
{
    const auto it = Skins().find(name);
    if (it == Skins().end()) return false;
    const SkinData& d = it->second.data;
    out = UISkinInfo();
    out.name = d.name;
    out.file = d.display;
    out.base = d.base;
    for (const auto& a : d.atlases)
    {
        UISkinAtlasRef ref;
        ref.name = a.name;
        ref.image = a.image;
        ref.regions = a.regions;
        ref.nearest = a.nearest;
        out.atlases.push_back(ref);
    }
    return true;
}

std::string UISkin_FieldReference()
{
    const ScreenTheme defaults = MakeDefaultScreenTheme();
    std::string text;
    for (const auto& field : UIThemeFields())
    {
        text += field.name + "  " + field.type;
        if (field.type == "number") text += "  " + FloatText(field.minimum) + ".." + FloatText(field.maximum);
        text += "  default " + ValueText(field.read(defaults));
        if (field.shorthand) text += "  (sets all four edges at once)";
        text += "\n";
    }
    return text;
}
