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
#include <cctype>
#include <charconv>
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
    // Modification times of the image and regions files when the atlas was registered
    // (UISkin_ReloadChanged compares them to notice edited art).
    fs::file_time_type imageTime{}, regionsTime{};
};

struct Pending
{
    AtlasDef def;
    std::string key, display;
};

// True while the skin loader itself registers an atlas (the replace hook ignores that).
bool& SkinRegistering() { static bool b = false; return b; }
std::string& LastClash() { static std::string s; return s; }

// A program that registers an atlas name a loaded skin already registered, with other files, replaces
// the skin's art: warn, naming both. Nothing else changes (atlas names are global to the program).
void OnAtlasReplaced(const std::string& name, const std::string& png, const std::string& json);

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

// Every path string this file takes or gives is UTF-8: a std::string becomes a path with u8path
// and a path becomes text with generic_u8string, so a file name with any Unicode character
// works on Windows too (the code page of the process plays no part). What still assumes plain
// ASCII on Windows: the atlas image and regions files, which are handed on as std::string to
// UIAtlas_Register and the texture backend (see ui_skin_file.h).
fs::path PathOf(const std::string& text) { return fs::u8path(text); }
std::string TextOf(const fs::path& path) { return path.generic_u8string(); }

std::string KeyOf(const std::string& path)
{
    std::error_code ec;
    const fs::path absolute = fs::absolute(PathOf(path), ec);
    return TextOf((ec ? PathOf(path) : absolute).lexically_normal());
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

constexpr std::uintmax_t kMaxSkinBytes = 4u * 1024u * 1024u;   // a skin file is text: 4 MB is far more than it needs
constexpr int kMaxNesting = 8;                                  // the format needs 3

// A parse that builds nothing: it only counts how deep the arrays and objects nest and stops
// at the first level past the limit, so a hostile file cannot make the real parse, the copies
// or the destructors recurse deeply.
struct DepthProbe
{
    int depth = 0;
    bool tooDeep = false;
    bool Enter()
    {
        if (++depth > kMaxNesting) { tooDeep = true; return false; }
        return true;
    }
    bool null() { return true; }
    bool boolean(bool) { return true; }
    bool number_integer(Json::number_integer_t) { return true; }
    bool number_unsigned(Json::number_unsigned_t) { return true; }
    bool number_float(Json::number_float_t, const std::string&) { return true; }
    bool string(std::string&) { return true; }
    bool binary(Json::binary_t&) { return true; }
    bool start_object(std::size_t) { return Enter(); }
    bool key(std::string&) { return true; }
    bool end_object() { --depth; return true; }
    bool start_array(std::size_t) { return Enter(); }
    bool end_array() { --depth; return true; }
    bool parse_error(std::size_t, const std::string&, const Json::exception&) { return false; }
};

bool IsReservedDeviceName(std::string stem)
{
    while (!stem.empty() && (stem.back() == ' ' || stem.back() == '.')) stem.pop_back();
    for (char& ch : stem) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL" || stem == "CONIN$" || stem == "CONOUT$") return true;
    return stem.size() == 4 && (stem.compare(0, 3, "COM") == 0 || stem.compare(0, 3, "LPT") == 0) && stem[3] >= '1' && stem[3] <= '9';
}

// Empty when `text` is an acceptable atlas path (relative, a plain file name path), else why not.
// Checked on the text itself and on every platform alike, so a skin behaves the same everywhere:
// a leading slash or backslash (absolute, UNC, device paths), a ':' (drive letter, stream) and a
// Windows device or reserved name in any component are refused. ".." is allowed.
std::string RelativePathProblem(const std::string& text)
{
    if (text.empty()) return "must not be empty";
    if (text[0] == '/' || text[0] == '\\')
        return "must be a relative path: an absolute path, a UNC path (\\\\host\\share or //host/share) and a device path are refused";
    if (text.find(':') != std::string::npos)
        return "must be a relative path: a drive letter or a ':' is refused";
    if (text.find('\0') != std::string::npos) return "must not contain a NUL character";
    size_t start = 0;
    for (;;)
    {
        size_t end = text.find_first_of("/\\", start);
        if (end == std::string::npos) end = text.size();
        const std::string part = text.substr(start, end - start);
        if (IsReservedDeviceName(part.substr(0, part.find('.'))))
            return "must be a relative path to a file: '" + part + "' is a device name";
        if (end == text.size()) break;
        start = end + 1;
    }
    return std::string();
}

bool ParseFile(const std::string& openPath, const std::string& display, SkinData& d, fs::file_time_type& time,
               UISkinMessages* out)
{
    std::error_code ec;
    const fs::path file = PathOf(openPath);
    time = fs::last_write_time(file, ec);
    const fs::file_status status = fs::status(file, ec);
    if (ec || !fs::exists(status))
    {
        Report(out, true, display, "", "cannot open the file");
        return false;
    }
    if (!fs::is_regular_file(status))
    {
        Report(out, true, display, "", "not a regular file (a folder, a pipe or a device)");
        return false;
    }
    const std::string limitText = "the file is larger than the limit of 4 MB (" + std::to_string(kMaxSkinBytes) + " bytes)";
    const std::uintmax_t size = fs::file_size(file, ec);
    if (!ec && size > kMaxSkinBytes)
    {
        Report(out, true, display, "", limitText);
        return false;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in)
    {
        Report(out, true, display, "", "cannot open the file");
        return false;
    }
    std::string text;
    {
        char chunk[16384];
        while (in)
        {
            in.read(chunk, sizeof chunk);
            text.append(chunk, static_cast<size_t>(in.gcount()));
            if (text.size() > kMaxSkinBytes)
            {
                Report(out, true, display, "", limitText);
                return false;
            }
        }
    }

    {
        DepthProbe probe;
        Json::sax_parse(text, &probe, Json::input_format_t::json, true, true);
        if (probe.tooDeep)
        {
            Report(out, true, display, "", "the JSON is nested deeper than " + std::to_string(kMaxNesting) + " levels");
            return false;
        }
    }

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
            const fs::path folder = PathOf(d.key).parent_path();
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
                    else if (k > 0)
                    {
                        // The files of an atlas are found relative to the skin file; an absolute or
                        // network path would let a downloaded skin make the program open any file or
                        // reach any host.
                        const std::string problem = RelativePathProblem(entry[required[k]].get<std::string>());
                        if (!problem.empty())
                        {
                            fail(at + "." + required[k], problem);
                            complete = false;
                        }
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
                def.image = TextOf((folder / PathOf(entry["image"].get<std::string>())).lexically_normal());
                def.regions = TextOf((folder / PathOf(entry["regions"].get<std::string>())).lexically_normal());
                d.atlases.push_back(def);
            }
        }
    }

    if (j.contains("style") && !j["style"].is_object())
        fail("style", "must be an object");
    else if (j.contains("style"))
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

// ParseFile for callers: any exception (a file name or path that cannot be converted, an
// allocation that fails) becomes one error message and the skin is not loaded.
bool ReadSkin(const std::string& openPath, const std::string& display, SkinData& d, fs::file_time_type& time,
              UISkinMessages* out)
{
    try
    {
        return ParseFile(openPath, display, d, time, out);
    }
    catch (const std::exception& e)
    {
        Report(out, true, display, "", std::string("the file cannot be read: ") + e.what());
        return false;
    }
}

// ---- Registering one skin ----------------------------------------------------

void OnAtlasReplaced(const std::string& name, const std::string& png, const std::string& json)
{
    LastClash().clear();
    if (SkinRegistering()) return;
    const auto owner = Owners().find(name);
    if (owner == Owners().end()) return;
    if (KeyOf(png) == KeyOf(owner->second.def.image) && KeyOf(json) == KeyOf(owner->second.def.regions)) return;
    LastClash() = "atlas '" + name + "' was registered by the skin file " + owner->second.display + " (" + owner->second.def.image + ", " +
                  owner->second.def.regions + ") and the program now registers it with other files (" + png + ", " + json +
                  "); the skin's art is replaced. Atlas names are global to the program: use another name.";
    LOG_WARN("UISkin: %s", LastClash().c_str());
}

enum class AtlasResult { Registered, Left, Queued, Failed };

AtlasResult RegisterAtlas(const AtlasDef& def, const std::string& key, const std::string& display, UISkinMessages* out,
                          bool allowQueue, bool force = false)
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
    if (!force && owner != owners.end() && SameAtlas(owner->second.def, def) && (live || owner->second.queued))
        return AtlasResult::Left;

    // A regular file: a pipe or a device would block the read for ever.
    std::error_code ec;
    if (!fs::is_regular_file(PathOf(def.image), ec))
    {
        Report(out, false, display, "atlases", "atlas '" + def.name + "': image file not found: " + def.image);
        return AtlasResult::Failed;
    }
    if (!fs::is_regular_file(PathOf(def.regions), ec))
    {
        Report(out, false, display, "atlases", "atlas '" + def.name + "': regions file not found: " + def.regions);
        return AtlasResult::Failed;
    }
    // Read before the registration: a file that changes during it is noticed at the next reload.
    std::error_code timeError;
    const fs::file_time_type imageTime = fs::last_write_time(PathOf(def.image), timeError);
    const fs::file_time_type regionsTime = fs::last_write_time(PathOf(def.regions), timeError);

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
        entry.imageTime = imageTime;
        entry.regionsTime = regionsTime;
        owners[def.name] = entry;
        return AtlasResult::Queued;
    }

    bool ok = false;
    {
        AtlasPathGuard guard;
        struct RegisteringFlag
        {
            RegisteringFlag() { UIAtlas_SetReplaceHook(&OnAtlasReplaced); SkinRegistering() = true; }
            ~RegisteringFlag() { SkinRegistering() = false; }
        } registering;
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
    entry.imageTime = imageTime;
    entry.regionsTime = regionsTime;
    owners[def.name] = entry;
    return AtlasResult::Registered;
}

// True when `skin` draws with the atlas: it lists it, or an skin slot (its own or inherited) names it.
bool UsesAtlas(const LoadedSkin& skin, const std::string& atlas)
{
    for (const auto& a : skin.data.atlases)
        if (a.name == atlas) return true;
    for (const auto& field : UIThemeFields())
        if (EndsWith(field.name, ".atlas") && field.type == "string" && field.read(skin.theme).get<std::string>() == atlas)
            return true;
    return false;
}

// Art reload: when the image or the regions file of a registered atlas changed on disk, registers
// the atlas again (the cache destroys the old texture and regions and builds new ones; widgets look
// a region up by name every time they draw, so none holds an old id; the Vulkan texture backend
// frees the old image only after the frames in flight). The new regions file is read first: if it
// is not JSON (an editor half way through a write), the registered atlas is left as it is, a
// warning is given, and the change is not looked at again until the file changes again. Returns
// true when the atlas was registered again; `failed` is set when it was torn down and the new files
// did not register (the owner entry is gone then and the slots fall back to colour).
bool ReloadAtlasArt(const std::string& name, UISkinMessages* out, bool& failed)
{
    failed = false;
    auto& owners = Owners();
    const auto found = owners.find(name);
    if (found == owners.end() || found->second.queued || !UIAtlas_IsRegistered(name) || !UIAtlas_HasTextureBackend()) return false;
    AtlasOwner& owner = found->second;
    std::error_code imageError, regionsError;
    const fs::file_time_type imageTime = fs::last_write_time(PathOf(owner.def.image), imageError);
    const fs::file_time_type regionsTime = fs::last_write_time(PathOf(owner.def.regions), regionsError);
    if (imageError || regionsError) return false;   // a file that is gone: the registered art stays
    if (imageTime == owner.imageTime && regionsTime == owner.regionsTime) return false;
    owner.imageTime = imageTime;     // a problem is reported once, not at every call
    owner.regionsTime = regionsTime;

    {
        std::ifstream in(PathOf(owner.def.regions), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        const Json parsed = Json::parse(text, nullptr, false, true);
        if (!in || parsed.is_discarded() || !parsed.is_object())
        {
            Report(out, false, owner.display, "atlases", "atlas '" + name + "': the changed regions file cannot be read as JSON; "
                   "the registered art stays until the file changes again");
            return false;
        }
    }
    const AtlasDef def = owner.def;
    const std::string key = owner.key, display = owner.display;
    const AtlasResult result = RegisterAtlas(def, key, display, out, false, true);
    failed = result == AtlasResult::Failed;
    return result == AtlasResult::Registered;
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

// The shortest text that reads back as the same float. std::to_chars does not look at the C
// locale (printf and strtod would write "0,5" under a comma-decimal setlocale, which is two
// numbers inside an array).
std::string FloatText(double value)
{
    const float f = static_cast<float>(value);
    char buffer[64];
    const std::to_chars_result result = std::to_chars(buffer, buffer + sizeof buffer, f);
    return std::string(buffer, result.ptr);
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
    if (!ReadSkin(path, path, d, time, messages)) return false;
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
    try
    {
        fs::directory_iterator it(PathOf(folder), ec), end;
        if (ec)
        {
            Report(messages, true, folder, "", "cannot read the folder");
            return 0;
        }
        // The suffix is matched on the native path string, never on a narrow conversion of the
        // name: a name with a character the code page lacks (an emoji, CJK) must not throw. One
        // entry that cannot be handled is one message; the others are still looked at.
        static const fs::path::string_type suffix = fs::path(".skin.json").native();
        for (; it != end; it.increment(ec))
        {
            if (ec) break;
            try
            {
                const fs::path::string_type name = it->path().filename().native();
                std::error_code regular;
                if (name.size() >= suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0 &&
                    it->is_regular_file(regular))
                    files.push_back(it->path());
            }
            catch (const std::exception& e)
            {
                Report(messages, true, folder, "", std::string("a file name in the folder cannot be read: ") + e.what());
            }
        }
    }
    catch (const std::exception& e)
    {
        Report(messages, true, folder, "", std::string("the folder cannot be read: ") + e.what());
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
        std::string shown;
        try
        {
            shown = file.u8string();
        }
        catch (const std::exception&)
        {
            Report(messages, true, folder, "", "a file name in the folder cannot be read");
            continue;
        }
        if (!ReadSkin(shown, shown, item.d, item.time, messages)) continue;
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
    // A skin file holds atlas paths relative to itself; the loader refuses any other kind. An
    // atlas that cannot be written relative to the folder of this file (it lies on another drive,
    // or the caller gave an absolute path) is refused here instead of writing a file that would
    // not load.
    for (const auto& a : atlases)
        for (const std::string* p : { &a.image, &a.regions })
        {
            const std::string problem = RelativePathProblem(*p);
            if (!problem.empty())
                return refuse("cannot save: the atlas '" + a.name + "' has the path '" + *p + "', which cannot be written in a skin file (" + problem +
                              "). Keep the atlas files in the folder of the skin file or in a folder on the same drive.");
        }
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
    const fs::path destination = PathOf(path);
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
        const fs::file_time_type t = fs::last_write_time(PathOf(kv.second.data.key), ec);
        if (!ec && t != kv.second.time) changed.push_back(kv.first);
    }
    std::set<std::string> reloaded;
    if (!changed.empty())
    {
        std::stable_sort(changed.begin(), changed.end(), [](const std::string& a, const std::string& b) { return Depth(a) < Depth(b); });
        for (const auto& name : changed)
        {
            const std::string key = skins[name].data.key, display = skins[name].data.display;
            SkinData d;
            fs::file_time_type time;
            const bool read = ReadSkin(key, display, d, time, messages);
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
    }

    // Art: an image or regions file that changed under the same paths. Every skin that uses such an
    // atlas counts as reloaded.
    std::vector<std::string> atlasNames;
    for (const auto& kv : Owners()) atlasNames.push_back(kv.first);
    std::set<std::string> artReloaded, artFailed;
    for (const auto& atlas : atlasNames)
    {
        bool failed = false;
        if (ReloadAtlasArt(atlas, messages, failed)) artReloaded.insert(atlas);
        if (failed) artFailed.insert(atlas);
    }
    if (!artReloaded.empty() || !artFailed.empty())
    {
        std::set<std::string> touched = artReloaded;
        touched.insert(artFailed.begin(), artFailed.end());
        for (const auto& kv : Skins())
        {
            bool uses = false;
            for (const auto& atlas : artReloaded) uses = uses || UsesAtlas(kv.second, atlas);
            bool affected = uses;
            for (const auto& atlas : artFailed) affected = affected || UsesAtlas(kv.second, atlas);
            if (!affected) continue;
            CheckSlots(kv.second, &touched, artFailed, messages);   // a region the new regions file no longer has
            if (uses) reloaded.insert(kv.first);
        }
        if (reloaded.count(g_screenTheme.name)) SetActiveScreenTheme(g_screenTheme.name);
    }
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

const std::string& UISkin_LastAtlasClash()
{
    return LastClash();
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
