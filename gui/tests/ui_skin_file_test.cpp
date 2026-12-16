// SPDX-License-Identifier: MIT
// Native test for skin files (ui/ui_skin_file.*): load, base, atlases, save,
// reload, start-up order. No GPU: a fake UITextureBackend records what it is
// asked to load. Fixture files are written by the test into a scratch folder
// next to the test program.
#include "ui_skin_file.h"
#include "ui_theme_fields.h"
#include "ui_atlas_cache.h"
#include "ui_style_editor.h"

#include <chrono>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

// screen_theme.cpp needs these two; the style editor is not exercised here.
UIStyleEditor& UIStyleEditor::Get() { static UIStyleEditor instance; return instance; }
void UIStyleEditor::Activate(const ScreenTheme&, ScreenTheme&, UITheme&) {}

namespace fs = std::filesystem;
using Json = nlohmann::json;

static int failures = 0;
static void Check(bool ok, const char* name)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}

struct FakeBackend : UITextureBackend
{
    int loadCalls = 0, destroyCalls = 0;
    bool throwOnLoad = false;
    std::vector<std::string> paths;
    UITextureId next = 100;
    bool Load(const std::string& pngPath, bool, UITextureId& outId, int& outW, int& outH) override
    {
        if (throwOnLoad) throw std::runtime_error("the backend failed");
        ++loadCalls;
        paths.push_back(pngPath);
        outId = next++;
        outW = 64;
        outH = 32;
        return true;
    }
    void Destroy(UITextureId) override { ++destroyCalls; }
    bool FlippedV() const override { return false; }
};

static const char* kAtlasJson =
    "{\"frames\":[{\"filename\":\"a\",\"frame\":{\"x\":0,\"y\":0,\"w\":32,\"h\":8}},"
    "{\"filename\":\"b\",\"frame\":{\"x\":32,\"y\":8,\"w\":32,\"h\":8}}],"
    "\"meta\":{\"size\":{\"w\":64,\"h\":32}}}";

static fs::path g_root;
static fs::file_time_type g_clock;

static void WriteFile(const fs::path& path, const std::string& text)
{
    fs::create_directories(path.parent_path());
    std::ofstream f(path, std::ios::binary);
    f << text;
}
// Gives the file a modification time that no earlier call produced.
static void Touch(const fs::path& path)
{
    g_clock += std::chrono::seconds(10);
    fs::last_write_time(path, g_clock);
}
static std::string Str(const fs::path& path) { return path.generic_string(); }

static bool HasText(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }
static int Errors(const UISkinMessages& m) { int n = 0; for (const auto& x : m) n += x.error ? 1 : 0; return n; }
static int Warnings(const UISkinMessages& m) { int n = 0; for (const auto& x : m) n += x.error ? 0 : 1; return n; }

// Writes a skin that holds one mistake; expects false, exactly one error that names the file (and the
// field when `field` is not empty), nothing registered under `name`, and the skin `keep` untouched.
static void ExpectBadSkin(const char* label, const std::string& fileName, const std::string& text,
                          const std::string& field, const std::string& name)
{
    const fs::path file = g_root / "bad" / fileName;
    WriteFile(file, text);
    UISkinMessages messages;
    const bool loaded = UISkin_LoadFile(Str(file), &messages);
    const bool one = messages.size() == 1 && messages[0].error && HasText(messages[0].file, fileName) &&
                     !messages[0].text.empty() && (field.empty() || messages[0].field == field);
    const bool kept = ScreenTheme_IsRegistered("t_min") && MakeScreenThemeByName("t_min").colors.row.height == 40.f;
    Check(!loaded && one && (name.empty() || !ScreenTheme_IsRegistered(name)) && kept, label);
}

static std::string SkinText(const std::string& name, const std::string& base, const std::string& atlases,
                            const std::string& style)
{
    std::string text = "{ \"skin\": 1, \"name\": \"" + name + "\"";
    if (!base.empty()) text += ", \"base\": \"" + base + "\"";
    if (!atlases.empty()) text += ", \"atlases\": " + atlases;
    text += ", \"style\": " + style + " }";
    return text;
}

int main(int argc, char** argv)
{
    g_root = fs::absolute("skin_scratch");
    std::error_code ignored;
    fs::remove_all(g_root, ignored);
    fs::create_directories(g_root);
    g_clock = fs::file_time_type::clock::now();

    RegisterAllScreenThemes();
    FakeBackend be;
    UIAtlas_SetTextureBackend(&be);
    const ScreenTheme defaults = MakeDefaultScreenTheme();

    // A minimal skin: two fields, the default's values elsewhere.
    {
        const fs::path file = g_root / "min.skin.json";
        WriteFile(file, SkinText("t_min", "", "", "{ \"row.height\": 40, \"button.normalFill\": \"#336699\" }"));
        UISkinMessages messages;
        Check(UISkin_LoadFile(Str(file), &messages) && messages.empty(), "a minimal skin loads without messages");
        Check(ScreenTheme_IsRegistered("t_min"), "the skin is registered under its name");
        const ScreenTheme theme = MakeScreenThemeByName("t_min");
        const Json diff = UIThemeFields_Diff(theme, defaults);
        Check(theme.name == "t_min" && diff.size() == 2 && diff.contains("row.height") && diff.contains("button.normalFill") &&
              theme.colors.row.height == 40.f, "it differs from the default in exactly the two fields it names");
    }

    // The messages pointer is optional.
    Check(UISkin_LoadFile(Str(g_root / "min.skin.json")), "loading without a message list works");
    Check(!UISkin_LoadFile(Str(g_root / "no_such_file.skin.json")), "a missing file does not load");

    // Mistakes: one error, naming the file; nothing registered; the earlier skin stays.
    ExpectBadSkin("invalid JSON", "bad_json.skin.json", "{ \"skin\": 1, \"name\": ", "", "");
    ExpectBadSkin("missing name", "bad_noname.skin.json", "{ \"skin\": 1, \"style\": {} }", "name", "");
    ExpectBadSkin("skin version 2", "bad_version.skin.json", "{ \"skin\": 2, \"name\": \"t_v2\", \"style\": {} }", "skin", "t_v2");
    ExpectBadSkin("unknown top-level key", "bad_key.skin.json",
                  "{ \"skin\": 1, \"name\": \"t_key\", \"styles\": {} }", "styles", "t_key");
    ExpectBadSkin("unknown style field", "bad_field.skin.json",
                  SkinText("t_field", "", "", "{ \"row.hieght\": 40 }"), "row.hieght", "t_field");
    ExpectBadSkin("bad colour string", "bad_color.skin.json",
                  SkinText("t_color", "", "", "{ \"button.normalFill\": \"#12G\" }"), "button.normalFill", "t_color");
    ExpectBadSkin("number out of range", "bad_range.skin.json",
                  SkinText("t_range", "", "", "{ \"row.height\": 100000 }"), "row.height", "t_range");
    // A broken file of the same name leaves the loaded skin as it was.
    ExpectBadSkin("a bad file of an existing name changes nothing", "bad_same.skin.json",
                  SkinText("t_min", "", "", "{ \"row.height\": 100000 }"), "row.height", "");

    // Base: B on A on default, values layered in that order; folders load in either file order.
    {
        const fs::path forward = g_root / "forward";
        WriteFile(forward / "a.skin.json", SkinText("t_a", "", "", "{ \"row.height\": 41, \"row.gap\": 3 }"));
        WriteFile(forward / "b.skin.json", SkinText("t_b", "t_a", "", "{ \"row.height\": 42, \"text.scale\": 2 }"));
        WriteFile(forward / "readme.txt", "not a skin");
        WriteFile(forward / "other.json", "not a skin either");
        UISkinMessages messages;
        Check(UISkin_LoadFolder(Str(forward), &messages) == 2 && messages.empty(), "a folder loads its two skins, ignoring other files");
        const ScreenTheme b = MakeScreenThemeByName("t_b");
        Check(b.colors.row.height == 42.f && b.colors.row.gap == 3.f && b.colors.textScale == 2.f &&
              b.colors.button.borderThickness == defaults.colors.button.borderThickness,
              "B layers over A over the default");
        Check(MakeScreenThemeByName("t_a").colors.row.height == 41.f && MakeScreenThemeByName("t_a").colors.textScale == defaults.colors.textScale,
              "A is not changed by B");

        const fs::path reverse = g_root / "reverse";
        WriteFile(reverse / "a.skin.json", SkinText("t_b2", "t_a2", "", "{ \"row.height\": 42 }"));
        WriteFile(reverse / "b.skin.json", SkinText("t_a2", "", "", "{ \"row.height\": 41, \"row.gap\": 3 }"));
        messages.clear();
        Check(UISkin_LoadFolder(Str(reverse), &messages) == 2 && messages.empty(), "a folder whose base file sorts last loads too");
        const ScreenTheme b2 = MakeScreenThemeByName("t_b2");
        Check(b2.colors.row.height == 42.f && b2.colors.row.gap == 3.f, "the derived skin sees its base");

        // One bad file in a folder does not stop the others.
        const fs::path mixed = g_root / "mixed";
        WriteFile(mixed / "good.skin.json", SkinText("t_good", "", "", "{ \"row.gap\": 5 }"));
        WriteFile(mixed / "broken.skin.json", "{ nope");
        messages.clear();
        Check(UISkin_LoadFolder(Str(mixed), &messages) == 1 && Errors(messages) == 1 && ScreenTheme_IsRegistered("t_good"),
              "a broken file in a folder is reported and the others still load");
    }

    // Atlases.
    {
        const fs::path art = g_root / "art";
        WriteFile(art / "art.png", "");
        WriteFile(art / "art2.png", "");
        WriteFile(art / "art.json", kAtlasJson);
        const std::string atlas = "[ { \"name\": \"t_art\", \"image\": \"art.png\", \"regions\": \"art.json\" } ]";
        const std::string style = "{ \"button.skin.enabled\": true, \"button.skin.atlas\": \"t_art\", \"button.skin.region\": \"a\" }";
        WriteFile(art / "skin1.skin.json", SkinText("t_skin1", "", atlas, style));

        UIAtlas_SetPath("data/");
        UISkinMessages messages;
        const int before = be.loadCalls;
        Check(UISkin_LoadFile(Str(art / "skin1.skin.json"), &messages) && messages.empty(), "a skin with an atlas loads without messages");
        const std::string wanted = Str(fs::absolute(art / "art.png").lexically_normal());
        Check(be.loadCalls == before + 1 && be.paths.back() == wanted, "the atlas image path is resolved against the skin's folder");
        Check(UIAtlas_GetPath() == "data/", "the atlas cache's path prefix is restored");
        UIAtlas_SetPath("");
        UIAtlasRegion region;
        Check(UIAtlas_IsRegistered("t_art") && UIAtlas_FindRegion("t_art", "a", region), "the atlas is registered with its regions");

        WriteFile(art / "skin2.skin.json", SkinText("t_skin2", "", atlas, style));
        messages.clear();
        Check(UISkin_LoadFile(Str(art / "skin2.skin.json"), &messages) && messages.empty() && be.loadCalls == before + 1,
              "the same atlas named by a second skin is loaded once");

        const std::string other = "[ { \"name\": \"t_art\", \"image\": \"art2.png\", \"regions\": \"art.json\" } ]";
        WriteFile(art / "skin3.skin.json", SkinText("t_skin3", "", other, "{}"));
        messages.clear();
        const bool loaded = UISkin_LoadFile(Str(art / "skin3.skin.json"), &messages);
        Check(!loaded && messages.size() == 1 && messages[0].error && HasText(messages[0].file, "skin3.skin.json") &&
              HasText(messages[0].text, "skin1.skin.json") && !ScreenTheme_IsRegistered("t_skin3"),
              "a different atlas under an existing name is an error naming both files");
        Check(UIAtlas_FindRegion("t_art", "a", region) && be.loadCalls == before + 1, "the first atlas is untouched by the refusal");

        // Nearest filtering is read.
        WriteFile(art / "nearest.skin.json", SkinText("t_nearest", "",
            "[ { \"name\": \"t_near\", \"image\": \"art.png\", \"regions\": \"art.json\", \"filter\": \"nearest\" } ]", "{}"));
        Check(UISkin_LoadFile(Str(art / "nearest.skin.json")) && UIAtlas_IsRegistered("t_near"), "an atlas with filter nearest loads");
        WriteFile(art / "badfilter.skin.json", SkinText("t_badfilter", "",
            "[ { \"name\": \"t_bf\", \"image\": \"art.png\", \"regions\": \"art.json\", \"filter\": \"cubic\" } ]", "{}"));
        messages.clear();
        Check(!UISkin_LoadFile(Str(art / "badfilter.skin.json"), &messages) && messages.size() == 1 && messages[0].error,
              "an unknown atlas filter is an error");
    }

    // Missing art: the skin registers; one warning each.
    {
        const fs::path dir = g_root / "missing";
        WriteFile(dir / "art.png", "");
        WriteFile(dir / "art.json", kAtlasJson);
        const std::string slot = "{ \"button.skin.enabled\": true, \"button.skin.atlas\": \"t_m_ATLAS\", \"button.skin.region\": \"REGION\" }";
        auto skin = [&](const char* name, const char* atlasName, const char* image, const char* regions, const char* region)
        {
            std::string style = slot;
            style.replace(style.find("t_m_ATLAS"), 9, atlasName);
            style.replace(style.find("REGION"), 6, region);
            const std::string atlas = std::string("[ { \"name\": \"") + atlasName + "\", \"image\": \"" + image + "\", \"regions\": \"" + regions + "\" } ]";
            WriteFile(dir / (std::string(name) + ".skin.json"), SkinText(name, "", atlas, style));
            return Str(dir / (std::string(name) + ".skin.json"));
        };
        UISkinMessages messages;
        Check(UISkin_LoadFile(skin("t_noimg", "t_m_noimg", "nope.png", "art.json", "a"), &messages) && messages.size() == 1 &&
              !messages[0].error && HasText(messages[0].text, "nope.png") && ScreenTheme_IsRegistered("t_noimg") &&
              !UIAtlas_IsRegistered("t_m_noimg"), "missing image file: the skin registers, one warning");
        messages.clear();
        Check(UISkin_LoadFile(skin("t_noreg", "t_m_noreg", "art.png", "nope.json", "a"), &messages) && messages.size() == 1 &&
              !messages[0].error && HasText(messages[0].text, "nope.json") && ScreenTheme_IsRegistered("t_noreg"),
              "missing regions file: the skin registers, one warning");
        messages.clear();
        Check(UISkin_LoadFile(skin("t_noregion", "t_m_ok", "art.png", "art.json", "zzz"), &messages) && messages.size() == 1 &&
              !messages[0].error && HasText(messages[0].text, "button.skin") && HasText(messages[0].text, "t_m_ok") &&
              HasText(messages[0].text, "zzz") && ScreenTheme_IsRegistered("t_noregion"),
              "a region that is not in the atlas: the skin registers, one warning naming slot, atlas and region");
        messages.clear();
        Check(UISkin_LoadFile(skin("t_goodregion", "t_m_ok", "art.png", "art.json", "b"), &messages) && messages.empty(),
              "a region that exists gives no warning");
    }

    // Base problems.
    {
        const fs::path dir = g_root / "bases";
        WriteFile(dir / "orphan.skin.json", SkinText("t_orphan", "t_nobody", "", "{}"));
        UISkinMessages messages;
        Check(!UISkin_LoadFile(Str(dir / "orphan.skin.json"), &messages) && messages.size() == 1 && messages[0].error &&
              HasText(messages[0].text, "t_orphan") && HasText(messages[0].text, "t_nobody") && !ScreenTheme_IsRegistered("t_orphan"),
              "base not found: an error naming both skins");
        WriteFile(dir / "self.skin.json", SkinText("t_self", "t_self", "", "{}"));
        messages.clear();
        Check(!UISkin_LoadFile(Str(dir / "self.skin.json"), &messages) && messages.size() == 1 && messages[0].error &&
              HasText(messages[0].text, "t_self") && !ScreenTheme_IsRegistered("t_self"), "a skin based on itself is an error");

        const fs::path cycle = dir / "cycle";
        WriteFile(cycle / "a.skin.json", SkinText("t_ca", "t_cb", "", "{}"));
        WriteFile(cycle / "b.skin.json", SkinText("t_cb", "t_ca", "", "{}"));
        WriteFile(cycle / "c.skin.json", SkinText("t_cc", "t_ca", "", "{}"));
        WriteFile(cycle / "d.skin.json", SkinText("t_cd", "", "", "{ \"row.gap\": 6 }"));
        messages.clear();
        const int count = UISkin_LoadFolder(Str(cycle), &messages);
        bool named = true;
        for (const auto& m : messages) if (m.error && (m.file.find("a.skin.json") != std::string::npos || m.file.find("b.skin.json") != std::string::npos))
            named = named && HasText(m.text, "t_ca") && HasText(m.text, "t_cb");
        Check(count == 1 && Errors(messages) == 3 && named && !ScreenTheme_IsRegistered("t_ca") && !ScreenTheme_IsRegistered("t_cb") &&
              !ScreenTheme_IsRegistered("t_cc") && ScreenTheme_IsRegistered("t_cd"),
              "a cycle of bases: errors name the skins, the call returns, an unrelated skin still loads");
    }

    // Start-up order: no backend installed.
    {
        const fs::path dir = g_root / "startup";
        WriteFile(dir / "art.png", "");
        WriteFile(dir / "art.json", kAtlasJson);
        const std::string atlas = "[ { \"name\": \"t_nb\", \"image\": \"art.png\", \"regions\": \"art.json\" } ]";
        WriteFile(dir / "nb.skin.json", SkinText("t_nb_skin", "", atlas,
            "{ \"button.skin.enabled\": true, \"button.skin.atlas\": \"t_nb\", \"button.skin.region\": \"zzz\" }"));
        UIAtlas_SetTextureBackend(nullptr);
        UISkinMessages messages;
        const int before = be.loadCalls;
        Check(UISkin_LoadFile(Str(dir / "nb.skin.json"), &messages) && messages.size() == 1 && !messages[0].error &&
              HasText(messages[0].text, "backend") && ScreenTheme_IsRegistered("t_nb_skin") && !UIAtlas_IsRegistered("t_nb"),
              "no backend: the skin registers, its atlas is queued, one warning says so");
        UIAtlas_SetTextureBackend(&be);
        messages.clear();
        Check(UISkin_RegisterPendingAtlases(&messages) == 1 && UIAtlas_IsRegistered("t_nb") && be.loadCalls == before + 1,
              "UISkin_RegisterPendingAtlases loads the queued atlas");
        Check(messages.size() == 1 && !messages[0].error && HasText(messages[0].text, "zzz"),
              "the slot check runs once the atlas exists");
        Check(UISkin_RegisterPendingAtlases() == 0, "nothing is left in the queue");

        // The next load call with a backend registers a queue as well.
        WriteFile(dir / "nb2.skin.json", SkinText("t_nb2_skin", "",
            "[ { \"name\": \"t_nb2\", \"image\": \"art.png\", \"regions\": \"art.json\" } ]", "{}"));
        UIAtlas_SetTextureBackend(nullptr);
        Check(UISkin_LoadFile(Str(dir / "nb2.skin.json")) && !UIAtlas_IsRegistered("t_nb2"), "a second queued atlas");
        UIAtlas_SetTextureBackend(&be);
        WriteFile(dir / "plain.skin.json", SkinText("t_plain", "", "", "{}"));
        Check(UISkin_LoadFile(Str(dir / "plain.skin.json")) && UIAtlas_IsRegistered("t_nb2"),
              "the next load made with a backend registers the queue");
    }

    // Save, then load.
    {
        ScreenTheme theme = MakeWindowsDarkScreenTheme();
        theme.name = "t_saved";
        theme.colors.row.height = 40.f;
        const fs::path file = g_root / "saved" / "saved.skin.json";
        fs::create_directories(file.parent_path());
        std::string error;
        Check(UISkin_SaveFile(Str(file), theme, "windows-dark", {}, &error) && error.empty(), "a skin file is saved");
        Json saved = Json::parse(std::ifstream(file));
        Check(saved["skin"] == 1 && saved["name"] == "t_saved" && saved["base"] == "windows-dark" && saved["style"] == Json::parse("{\"row.height\":40}"),
              "the saved file holds only the fields that differ from its base");
        Check(UISkin_LoadFile(Str(file)) && UIThemeFields_Dump(MakeScreenThemeByName("t_saved")) == UIThemeFields_Dump(theme),
              "a saved skin loads back to the same field dump");
        {
            // Editing a loaded skin and saving it back to its own file works (the name is the skin's own,
            // the file is the one it was loaded from), and the file then reloads.
            ScreenTheme edited = MakeScreenThemeByName("t_saved");
            edited.colors.row.height = 44.f;
            std::string again;
            Check(UISkin_SaveFile(Str(file), edited, "windows-dark", {}, &again) && again.empty(),
                  "a loaded skin is saved back to its own file");
            Touch(file);
            UISkinMessages reloadMessages;
            Check(UISkin_ReloadChanged(&reloadMessages) == 1 && reloadMessages.empty() &&
                  MakeScreenThemeByName("t_saved").colors.row.height == 44.f, "the file saved over itself reloads with the edit");
            Check(!UISkin_SaveFile(Str(g_root / "saved" / "other.skin.json"), edited, "windows-dark", {}, &again) && HasText(again, "already loaded"),
                  "the same name saved to another file is refused");
            Check(!fs::exists(g_root / "saved" / "other.skin.json"), "and writes nothing");
        }

        ScreenTheme second = MakeDefaultScreenTheme();
        second.name = "t_saved2";
        second.buttonSkin.enabled = true;
        second.buttonSkin.atlasName = "t_saved_atlas";
        second.buttonSkin.regionName = "a";
        second.buttonSkin.border[1] = 7;
        const fs::path file2 = g_root / "saved" / "saved2.skin.json";
        WriteFile(g_root / "saved" / "s.png", "");
        WriteFile(g_root / "saved" / "s.json", kAtlasJson);
        Check(UISkin_SaveFile(Str(file2), second, "default", { { "t_saved_atlas", "s.png", "s.json", true } }, &error), "a skin with an atlas is saved");
        UISkinMessages messages;
        Check(UISkin_LoadFile(Str(file2), &messages) && messages.empty() && UIAtlas_IsRegistered("t_saved_atlas") &&
              UIThemeFields_Dump(MakeScreenThemeByName("t_saved2")) == UIThemeFields_Dump(second), "its atlas and fields come back");
        {
            UISkinInfo info;
            Check(UISkin_Info("t_saved2", info) && info.name == "t_saved2" && info.base == "default" && info.atlases.size() == 1 &&
                  info.atlases[0].name == "t_saved_atlas" && info.atlases[0].nearest && fs::path(info.atlases[0].image).is_absolute() &&
                  fs::path(info.atlases[0].image).filename() == "s.png" && fs::path(info.atlases[0].regions).filename() == "s.json" &&
                  fs::equivalent(fs::path(info.file), file2),
                  "UISkin_Info gives the file, the base and the atlases (absolute paths) of a loaded skin");
            Check(!UISkin_Info("windows-dark", info) && !UISkin_Info("t_no_such_skin", info), "UISkin_Info is false for a built-in theme and an unknown name");
        }

        Check(!UISkin_SaveFile(Str(g_root / "saved" / "x.skin.json"), second, "t_no_such_base", {}, &error) && !error.empty(), "an unknown base is refused");
        second.name = "default";
        Check(!UISkin_SaveFile(Str(g_root / "saved" / "x.skin.json"), second, "default", {}, &error) && !error.empty(), "a skin cannot be saved as its own base");
        Check(!fs::exists(g_root / "saved" / "x.skin.json"), "a refused save writes nothing");
    }

    // Save refuses what the loader would refuse: duplicate atlas names, a built-in theme's name, a cycle of bases.
    {
        const fs::path dir = g_root / "loaderrules";
        fs::create_directories(dir);
        std::string error;

        ScreenTheme dup = MakeDefaultScreenTheme();
        dup.name = "t_dup_atlas";
        const fs::path dupFile = dir / "dup.skin.json";
        Check(!UISkin_SaveFile(Str(dupFile), dup, "default", { { "t_twice", "a.png", "a.json", false }, { "t_twice", "b.png", "b.json", false } }, &error) &&
              HasText(error, "t_twice") && !fs::exists(dupFile), "two atlases with the same name are refused, naming it, and nothing is written");

        ScreenTheme builtIn = MakeDefaultScreenTheme();
        builtIn.name = "windows-dark";
        const fs::path builtInFile = dir / "builtin.skin.json";
        Check(!UISkin_SaveFile(Str(builtInFile), builtIn, "default", {}, &error) && HasText(error, "windows-dark") && HasText(error, "built-in") &&
              !fs::exists(builtInFile), "a theme named like a built-in theme is refused and nothing is written");

        WriteFile(dir / "cyc_a.skin.json", SkinText("t_cyc_a", "default", "", "{}"));
        WriteFile(dir / "cyc_b.skin.json", SkinText("t_cyc_b", "t_cyc_a", "", "{}"));
        Check(UISkin_LoadFile(Str(dir / "cyc_a.skin.json")) && UISkin_LoadFile(Str(dir / "cyc_b.skin.json")), "two chained skins load");
        ScreenTheme cyc = MakeDefaultScreenTheme();
        cyc.name = "t_cyc_a";
        // Saved over its own file (the only way a loaded skin's name is accepted again), t_cyc_a with base t_cyc_b
        // would make a cycle: t_cyc_b is based on t_cyc_a.
        const fs::path cycFile = dir / "cyc_a.skin.json";
        const std::string before = SkinText("t_cyc_a", "default", "", "{}");
        Check(!UISkin_SaveFile(Str(cycFile), cyc, "t_cyc_b", {}, &error) && HasText(error, "cycle") && HasText(error, "t_cyc_a"),
              "a base whose chain leads back to the theme is refused, naming the cycle");
        std::ifstream cycIn(cycFile, std::ios::binary);
        Check(std::string((std::istreambuf_iterator<char>(cycIn)), std::istreambuf_iterator<char>()) == before, "the refused cycle save leaves the file as it was");
    }

    // Save checks what it wrote: a theme the file cannot hold is refused, naming the member, and nothing is written.
    {
        const fs::path dir = g_root / "refuse";
        fs::create_directories(dir);
        int n = 0;
        auto refused = [&](const char* label, const ScreenTheme& theme, const std::string& member)
        {
            const fs::path file = dir / ("refused" + std::to_string(n++) + ".skin.json");
            std::string error;
            const bool saved = UISkin_SaveFile(Str(file), theme, "default", {}, &error);
            Check(!saved && HasText(error, member) && !fs::exists(file), label);
        };
        ScreenTheme t = MakeDefaultScreenTheme();
        t.name = "t_refused";
        ScreenTheme nan = t;
        nan.colors.row.height = std::nanf("");
        refused("a NaN number is refused, naming row.height", nan, "row.height");
        ScreenTheme inf = t;
        inf.colors.row.gap = INFINITY;
        refused("an infinite number is refused, naming row.gap", inf, "row.gap");
        ScreenTheme hot = t;
        hot.colors.button.colors.normalFill = Vec4(1.5f, 0.2f, 0.2f, 1.f);
        refused("a colour channel of 1.5 is refused, naming button.normalFill", hot, "button.normalFill");
        ScreenTheme negative = t;
        negative.colors.panel.colors.normalBorder = Vec4(0.2f, -0.5f, 0.2f, 1.f);
        refused("a negative colour channel is refused, naming panel.normalBorder", negative, "panel.normalBorder");
        ScreenTheme nanColour = t;
        nanColour.colors.button.colors.capturingText = Vec4(0.2f, 0.2f, std::nanf(""), 1.f);
        refused("a NaN colour channel is refused, naming button.capturingText", nanColour, "button.capturingText");
        ScreenTheme tall = t;
        tall.colors.textScale = 5.f;
        refused("a number outside its field's range is refused, naming text.scale", tall, "text.scale");
        ScreenTheme skinNumber = t;
        skinNumber.tooltipSkin.border[1] = 100000;
        refused("a skin slot number outside its range is refused, naming tooltip.skin.border.top", skinNumber, "tooltip.skin.border.top");

        // An existing file at the path is left as it was.
        const fs::path existing = dir / "existing.skin.json";
        WriteFile(existing, "keep me");
        std::string error;
        Check(!UISkin_SaveFile(Str(existing), nan, "default", {}, &error) && HasText(error, "row.height"), "a refused save over an existing file reports the member");
        std::ifstream in(existing, std::ios::binary);
        const std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        Check(content == "keep me", "a refused save leaves the existing file untouched");

        // A value that is the same as the base's is not written, so a bad value there is not in the way.
        ScreenTheme ok = t;
        ok.colors.row.height = 31.f;
        Check(UISkin_SaveFile(Str(dir / "ok.skin.json"), ok, "default", {}, &error) && error.empty(), "a theme the file can hold is still saved");
    }

    // Round trip of every member of every theme the core registers.
    {
        double largest = 0.0;
        bool numbersExact = true, allInRange = true, loadedAll = true, membersEqual = true;
        // The three registered themes, and one with arbitrary values that no 8-bit hex or short number holds.
        ScreenTheme arbitrary = MakeDefaultScreenTheme();
        UIThemeFields_Apply(arbitrary, Json::parse(R"({
            "text.scale": 1.2345679, "row.height": 33.333333, "tooltip.maxWidth": 301.37, "slider.thumbCenterInset": 0.1,
            "button.normalFill": [0.123456789, 0.987654321, 0.0000123, 0.3333333], "panel.normalBorder": [0.001, 0.5, 0.999, 0.123456],
            "button.capturingFill": [0.31, 0.62, 0.93, 0.44], "row.capturingText": "#A1B2C3", "tooltip.hoveredFill": [0.9, 0.8, 0.7, 0.6],
            "scrollbar.thumb.capturingBorder": [0.05, 0.15, 0.25, 0.35], "overlay.floatingFill": [0.2, 0.3, 0.4, 0.5],
            "button.radius.topLeft": 3.5, "button.radius.bottomLeft": 1.25, "panel.radius.topRight": 7.75,
            "panel.outerPadding.top": 21.5, "tooltip.padding.right": 3.25, "tooltip.border": 2.5,
            "row.labelFraction": 0.37, "row.columnGap": 9.5, "row.highlightInset": 2.5, "scrollbar.minThumbHeight": 33.5,
            "scrollbar.maxThumbHeight": 120.5, "scrollbar.fixedThumbWidth": 14.5, "scrollbar.showWhenNotNeeded": true,
            "animation.hoverFadeSpeed": 7.7, "animation.capturePulseSpeed": 2.25, "layout.minPanelWidth": 150.5, "layout.minButtonHeight": 31.5,
            "button.width": 133.5, "button.gap": 11.5, "panel.footerHeight": 61.5, "panel.titleBarBorder": 2.5,
            "tooltip.skin.enabled": true, "tooltip.skin.atlas": "tips", "tooltip.skin.region": "tip", "tooltip.skin.rotation": 2,
            "tooltip.skin.border.left": 9, "tooltip.skin.border.top": 4, "tooltip.skin.selectedRegion": "tip_on",
            "scrollbar.thumbSkin.rotation": 1, "scrollbar.thumbSkin.hoverBrightness": 1.375
        })"));
        const std::pair<const char*, ScreenTheme> themes[] = { { "default", MakeScreenThemeByName("default") },
            { "windows-light", MakeScreenThemeByName("windows-light") }, { "windows-dark", MakeScreenThemeByName("windows-dark") },
            { "arbitrary", arbitrary } };
        for (const auto& entry : themes)
        {
            const char* name = entry.first;
            ScreenTheme original = entry.second;
            // Every Dump value is one that Apply accepts.
            const Json dump = UIThemeFields_Dump(original);
            for (auto it = dump.begin(); it != dump.end(); ++it)
            {
                ScreenTheme scratch = MakeDefaultScreenTheme();
                std::vector<UIThemeFieldError> errors;
                if (!UIThemeFields_Apply(scratch, Json{ { it.key(), it.value() } }, &errors))
                {
                    allInRange = false;
                    std::printf("  out of range: %s in %s = %s\n", it.key().c_str(), name, it.value().dump().c_str());
                }
            }
            original.name = std::string("rt-") + name;
            const fs::path file = g_root / "roundtrip" / (original.name + ".skin.json");
            fs::create_directories(file.parent_path());
            std::string error;
            if (!UISkin_SaveFile(Str(file), original, "default", {}, &error) || !UISkin_LoadFile(Str(file))) { loadedAll = false; continue; }
            const ScreenTheme loaded = MakeScreenThemeByName(original.name);
            Check(ScreenTheme_FirstDifference(loaded, original, 1e-6f).empty(),
                  (std::string("every member of '") + name + "' comes back from its file within 1e-6 (first difference: '" + ScreenTheme_FirstDifference(loaded, original, 1e-6f) + "')").c_str());
            // Exactness: every colour is written as the sRGB float that decodes to exactly the member, so a
            // theme comes back with tolerance 0, and a second save writes the very same bytes.
            const std::string exact = ScreenTheme_FirstDifference(loaded, original, 0.0f);
            Check(exact.empty(), (std::string("'") + name + "' comes back from its file EXACTLY, tolerance 0 (first difference: '" + exact + "')").c_str());
            int inexactChannels = 0, colourChannels = 0;
            for (const auto& field : UIThemeFields())
                if (field.type == "color")
                    for (int i = 0; i < 3; ++i)
                    {
                        ++colourChannels;
                        if (field.read(original)[i] != field.read(loaded)[i]) ++inexactChannels;
                    }
            std::printf("  '%s': %d of %d colour channels are written differently after a save and a load\n", name, inexactChannels, colourChannels);
            auto slurp = [](const fs::path& p) { std::ifstream f(p, std::ios::binary); return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>()); };
            const std::string firstFile = slurp(file);
            std::string again;
            Check(UISkin_SaveFile(Str(file), loaded, "default", {}, &again) && slurp(file) == firstFile,
                  (std::string("save, load, save of '") + name + "' gives byte-identical files (" + again + ")").c_str());
            UISkin_ReloadChanged();   // the second save touched the file: take its new time, so the reload tests below start quiet
            for (const auto& field : UIThemeFields())
            {
                const Json a = field.read(original), b = field.read(loaded);
                if (field.type == "color")
                {
                    for (int i = 0; i < 4; ++i)
                    {
                        const double d = std::fabs(a[i].get<double>() - b[i].get<double>());
                        if (d > largest) largest = d;
                        if (d > 1e-6) { membersEqual = false; std::printf("  colour differs: %s in %s\n", field.name.c_str(), name); }
                    }
                }
                else if (field.type == "number")
                {
                    const double d = std::fabs(a.get<double>() - b.get<double>());
                    if (d > largest) largest = d;
                    if (d != 0.0) numbersExact = false;
                    if (d > 1e-6) { membersEqual = false; std::printf("  number differs: %s in %s\n", field.name.c_str(), name); }
                }
                else if (a != b) { membersEqual = false; std::printf("  value differs: %s in %s\n", field.name.c_str(), name); }
            }
        }
        std::printf("largest round-trip difference: %.3g\n", largest);
        Check(loadedAll, "default, windows-light and windows-dark are saved and loaded");
        Check(allInRange, "no theme's dump holds a value outside its own field's range");
        Check(membersEqual, "every colour, number, bool and string comes back within 1e-6");
        Check(numbersExact, "numbers come back exactly");
    }

    // Reload.
    {
        const fs::path dir = g_root / "reload";
        const fs::path rfile = dir / "r.skin.json";
        WriteFile(rfile, SkinText("t_rl", "", "", "{ \"row.height\": 41 }"));
        UISkinMessages messages;
        Check(UISkin_LoadFile(Str(rfile)), "the skin to reload loads");
        SetActiveScreenTheme("t_rl");
        Check(UISkin_ReloadChanged(&messages) == 0 && messages.empty(), "nothing changed: nothing reloaded");

        WriteFile(rfile, SkinText("t_rl", "", "", "{ \"row.height\": 43 }"));
        Touch(rfile);
        Check(UISkin_ReloadChanged(&messages) == 1 && messages.empty() && MakeScreenThemeByName("t_rl").colors.row.height == 43.f,
              "a changed file reloads and the registered theme shows the new value");
        Check(g_screenTheme.name == "t_rl" && g_screenTheme.colors.row.height == 43.f, "the active theme is re-activated");
        Check(UISkin_ReloadChanged(&messages) == 0, "an unchanged file is not reloaded twice");

        // A skin based on a reloaded skin reloads too.
        const fs::path dfile = dir / "d.skin.json";
        WriteFile(dfile, SkinText("t_rld", "t_rl", "", "{ \"row.gap\": 4 }"));
        Check(UISkin_LoadFile(Str(dfile)) && MakeScreenThemeByName("t_rld").colors.row.height == 43.f, "the derived skin loads");
        WriteFile(rfile, SkinText("t_rl", "", "", "{ \"row.height\": 44 }"));
        Touch(rfile);
        Check(UISkin_ReloadChanged(&messages) == 2, "the changed skin and the skin based on it both reload");
        const ScreenTheme derived = MakeScreenThemeByName("t_rld");
        Check(derived.colors.row.height == 44.f && derived.colors.row.gap == 4.f, "the derived skin shows the new base value");

        // A mistake keeps the last good version and is reported once.
        WriteFile(rfile, "{ \"skin\": 1, \"name\": \"t_rl\", \"style\": { \"row.height\": 100000 } }");
        Touch(rfile);
        messages.clear();
        Check(UISkin_ReloadChanged(&messages) == 0 && messages.size() == 1 && messages[0].error && HasText(messages[0].file, "r.skin.json") &&
              messages[0].field == "row.height" && MakeScreenThemeByName("t_rl").colors.row.height == 44.f && g_screenTheme.colors.row.height == 44.f,
              "a broken file reports its error and the last good values stay");
        messages.clear();
        Check(UISkin_ReloadChanged(&messages) == 0 && messages.empty(), "the same broken file is not reported again");
        WriteFile(rfile, "{ \"skin\": 1, \"name\": \"t_rl\", \"base\": \"t_rld\", \"style\": { \"row.height\": 50 } }");
        Touch(rfile);
        messages.clear();
        Check(UISkin_ReloadChanged(&messages) == 0 && Errors(messages) == 1 && HasText(messages[0].text, "t_rld") &&
              MakeScreenThemeByName("t_rl").colors.row.height == 44.f, "a reload that would make a cycle of bases is refused");
        WriteFile(rfile, SkinText("t_other", "", "", "{ \"row.height\": 45 }"));
        Touch(rfile);
        messages.clear();
        Check(UISkin_ReloadChanged(&messages) == 0 && Errors(messages) == 1 && MakeScreenThemeByName("t_rl").colors.row.height == 44.f,
              "a reload that renames the skin is refused");
        WriteFile(rfile, SkinText("t_rl", "", "", "{ \"row.height\": 46 }"));
        Touch(rfile);
        messages.clear();
        Check(UISkin_ReloadChanged(&messages) == 2 && messages.empty() && MakeScreenThemeByName("t_rl").colors.row.height == 46.f &&
              g_screenTheme.colors.row.height == 46.f, "fixing the file reloads it again");
        SetActiveScreenTheme("default");
    }

    // Loading a file that is already loaded behaves like a reload.
    {
        const fs::path dir = g_root / "reload_by_load";
        const fs::path afile = dir / "a.skin.json", bfile = dir / "b.skin.json";
        WriteFile(afile, SkinText("t_la", "", "", "{ \"row.height\": 41, \"row.gap\": 3 }"));
        WriteFile(bfile, SkinText("t_lb", "t_la", "", "{ \"row.gap\": 4 }"));
        UISkinMessages messages;
        Check(UISkin_LoadFile(Str(afile), &messages) && UISkin_LoadFile(Str(bfile), &messages) && messages.empty(), "A and B (based on A) load");
        SetActiveScreenTheme("t_lb");
        Check(g_screenTheme.name == "t_lb" && g_screenTheme.colors.row.height == 41.f, "B is the active theme");

        WriteFile(afile, SkinText("t_la", "", "", "{ \"row.height\": 52, \"row.gap\": 3 }"));
        Check(UISkin_LoadFile(Str(afile), &messages) && messages.empty(), "A is loaded again after its file changed");
        Check(MakeScreenThemeByName("t_la").colors.row.height == 52.f, "A shows the new value");
        Check(MakeScreenThemeByName("t_lb").colors.row.height == 52.f && MakeScreenThemeByName("t_lb").colors.row.gap == 4.f,
              "B, based on A, was rebuilt on the new A");
        Check(g_screenTheme.name == "t_lb" && g_screenTheme.colors.row.height == 52.f && g_screenTheme.colors.row.gap == 4.f,
              "the active theme (B) was re-activated");
        Check(UISkin_ReloadChanged(&messages) == 0, "the load took the file's new time: nothing is reloaded again");

        // A broken A keeps the last good version, for A, for B and for the active theme.
        WriteFile(afile, "{ \"skin\": 1, \"name\": \"t_la\", \"style\": { \"row.height\": 100000 } }");
        messages.clear();
        Check(!UISkin_LoadFile(Str(afile), &messages) && Errors(messages) == 1 && messages[0].field == "row.height" &&
              MakeScreenThemeByName("t_la").colors.row.height == 52.f && MakeScreenThemeByName("t_lb").colors.row.height == 52.f &&
              g_screenTheme.colors.row.height == 52.f, "a broken A through LoadFile: an error, the values stay");

        // The same through LoadFolder, with the dependent in another folder.
        const fs::path folder = dir / "folder", other = dir / "other";
        WriteFile(folder / "fa.skin.json", SkinText("t_fa", "", "", "{ \"row.height\": 45 }"));
        WriteFile(other / "fb.skin.json", SkinText("t_fb", "t_fa", "", "{ \"row.gap\": 5 }"));
        messages.clear();
        Check(UISkin_LoadFolder(Str(folder), &messages) == 1 && UISkin_LoadFile(Str(other / "fb.skin.json"), &messages) && messages.empty(), "FA from a folder, FB (based on FA) from a file");
        SetActiveScreenTheme("t_fb");
        WriteFile(folder / "fa.skin.json", SkinText("t_fa", "", "", "{ \"row.height\": 47 }"));
        Check(UISkin_LoadFolder(Str(folder), &messages) == 1 && MakeScreenThemeByName("t_fa").colors.row.height == 47.f &&
              MakeScreenThemeByName("t_fb").colors.row.height == 47.f && g_screenTheme.colors.row.height == 47.f && g_screenTheme.colors.row.gap == 5.f,
              "LoadFolder of a loaded skin rebuilds the skin based on it and re-activates it");
        WriteFile(folder / "fa.skin.json", "{ nope");
        messages.clear();
        Check(UISkin_LoadFolder(Str(folder), &messages) == 0 && Errors(messages) == 1 && MakeScreenThemeByName("t_fb").colors.row.height == 47.f &&
              g_screenTheme.colors.row.height == 47.f, "a broken file through LoadFolder keeps the last good version");
        SetActiveScreenTheme("default");
    }

    // The atlas path prefix is put back on every way out.
    {
        const fs::path dir = g_root / "prefix";
        WriteFile(dir / "art.png", "");
        WriteFile(dir / "art.json", kAtlasJson);
        WriteFile(dir / "broken.json", "this is not json");
        WriteFile(dir / "badregions.skin.json", SkinText("t_badregions", "",
            "[ { \"name\": \"t_pfx_bad\", \"image\": \"art.png\", \"regions\": \"broken.json\" } ]", "{}"));
        WriteFile(dir / "throws.skin.json", SkinText("t_throws", "",
            "[ { \"name\": \"t_pfx_throw\", \"image\": \"art.png\", \"regions\": \"art.json\" } ]", "{}"));
        UIAtlas_SetPath("data/");
        UISkinMessages messages;
        Check(UISkin_LoadFile(Str(dir / "badregions.skin.json"), &messages) && Warnings(messages) == 1 && HasText(messages[0].text, "could not be registered") &&
              !UIAtlas_IsRegistered("t_pfx_bad") && UIAtlas_GetPath() == "data/",
              "an atlas that does not register: a warning, and the path prefix is restored");
        be.throwOnLoad = true;
        bool threw = false;
        try { UISkin_LoadFile(Str(dir / "throws.skin.json")); }
        catch (const std::exception&) { threw = true; }
        be.throwOnLoad = false;
        Check(threw && UIAtlas_GetPath() == "data/", "a backend that throws: the path prefix is restored");
        UIAtlas_SetPath("");
    }

    // Untrusted files: names the code page cannot hold, size, nesting, types, atlas paths.
    {
        // A folder with entries whose names have no mapping in the narrow code page (an emoji, CJK).
        // Created at run time through UTF-8 names: no such name is stored in the source tree.
        const fs::path dir = g_root / "unicode";
        fs::create_directories(dir);
        const std::string accented = std::string("Fr\xC3\xBC") + "hling-" + "\xF0\x9F\x8C\xB8" + ".skin.json";   // u-umlaut, emoji
        const std::string cjk = std::string("\xE6\x97\xA5") + "\xE6\x9C\xAC" + ".skin.json";                      // two CJK characters
        const std::string emojiText = std::string("note-") + "\xF0\x9F\x8C\xB8" + ".txt";
        WriteFile(dir / fs::u8path(accented), SkinText("t_uni_ok", "", "", "{ \"row.height\": 39 }"));
        WriteFile(dir / fs::u8path(cjk), "{ \"skin\": 1, \"name\": \"t_uni_bad\", \"style\": { \"row.hieght\": 1 } }");
        WriteFile(dir / fs::u8path(emojiText), "not a skin");
        WriteFile(dir / "plain.skin.json", SkinText("t_uni_plain", "", "", "{ \"row.height\": 38 }"));
        UISkinMessages messages;
        const int loaded = UISkin_LoadFolder(dir.u8string(), &messages);
        Check(loaded == 2 && ScreenTheme_IsRegistered("t_uni_ok") && ScreenTheme_IsRegistered("t_uni_plain") && !ScreenTheme_IsRegistered("t_uni_bad"),
              "a folder with entries named with emoji and CJK characters does not crash and loads the other skins");
        Check(Errors(messages) == 1 && messages.size() == 1 && HasText(messages[0].file, "\xE6\x97\xA5") && messages[0].field == "row.hieght",
              "the one bad skin with a non-ASCII name gives exactly one message, naming the file in UTF-8");
        Check(UISkin_LoadFile((dir / fs::u8path(accented)).u8string()) && MakeScreenThemeByName("t_uni_ok").colors.row.height == 39.f,
              "a skin file with a non-ASCII name loads by its UTF-8 path");

        // Size: more than 4 MB is refused before it is parsed.
        {
            const fs::path file = g_root / "bad" / "huge.skin.json";
            std::string text = SkinText("t_huge", "", "", "{}");
            text.append(static_cast<size_t>(4u * 1024u * 1024u) + 1 - text.size(), ' ');
            WriteFile(file, text);
            UISkinMessages m;
            Check(!UISkin_LoadFile(Str(file), &m) && m.size() == 1 && m[0].error && HasText(m[0].file, "huge.skin.json") && HasText(m[0].text, "4 MB") &&
                  !ScreenTheme_IsRegistered("t_huge"), "a skin file larger than 4 MB is refused, the message names the file and the limit");
            text.resize(4u * 1024u * 1024u);
            WriteFile(file, text);
            m.clear();
            Check(UISkin_LoadFile(Str(file), &m) && m.empty(), "a file of exactly 4 MB is read");
        }

        // Nesting: refused without building the document. 100000 levels would overflow the stack of a copy.
        {
            const size_t levels = 100000;
            const std::string deep = "{\"skin\":1,\"name\":\"t_deep\",\"style\":" + std::string(levels, '[') + std::string(levels, ']') + "}";
            const fs::path file = g_root / "bad" / "deep.skin.json";
            WriteFile(file, deep);
            UISkinMessages m;
            Check(deep.size() >= 200000 && !UISkin_LoadFile(Str(file), &m) && m.size() == 1 && m[0].error && HasText(m[0].text, "deeper than 8") &&
                  HasText(m[0].file, "deep.skin.json") && !ScreenTheme_IsRegistered("t_deep"),
                  "a 200 KB file of nested arrays is refused as too deep, without a crash");
            auto nested = [&](int n)
            {
                return "{\"skin\":1,\"name\":\"t_nest\",\"style\":{\"x\":" + std::string(n, '[') + std::string(n, ']') + "}}";
            };
            WriteFile(file, nested(7));   // top object 1, style 2, seven arrays: 9 levels
            m.clear();
            Check(!UISkin_LoadFile(Str(file), &m) && m.size() == 1 && HasText(m[0].text, "deeper than 8"), "nesting of 9 levels is refused");
            WriteFile(file, nested(6));   // 8 levels: allowed by the depth rule (the field check then refuses the unknown field)
            m.clear();
            Check(!UISkin_LoadFile(Str(file), &m) && m.size() == 1 && m[0].field == "x" && !HasText(m[0].text, "deeper"), "nesting of 8 levels is not refused for its depth");
        }

        // Types are checked before anything is copied.
        ExpectBadSkin("style is an array", "bad_style_array.skin.json", "{ \"skin\": 1, \"name\": \"t_sa\", \"style\": [1, 2] }", "style", "t_sa");
        ExpectBadSkin("style is a string", "bad_style_string.skin.json", "{ \"skin\": 1, \"name\": \"t_ss\", \"style\": \"x\" }", "style", "t_ss");
        ExpectBadSkin("atlases is an object", "bad_atlases_object.skin.json", "{ \"skin\": 1, \"name\": \"t_ao\", \"atlases\": {} }", "atlases", "t_ao");
        ExpectBadSkin("an atlas entry is a string", "bad_atlas_entry.skin.json", "{ \"skin\": 1, \"name\": \"t_ae\", \"atlases\": [ \"x\" ] }", "atlases[0]", "t_ae");
        ExpectBadSkin("an atlas image is a number", "bad_atlas_number.skin.json",
                      "{ \"skin\": 1, \"name\": \"t_an\", \"atlases\": [ { \"name\": \"a\", \"image\": 5, \"regions\": \"r.json\" } ] }", "atlases[0].image", "t_an");

        // Atlas paths must be relative: absolute, drive letter, UNC, device names are refused, naming the field.
        auto atlasSkin = [](const std::string& imageJson, const std::string& regionsJson)
        {
            return "{ \"skin\": 1, \"name\": \"t_path\", \"atlases\": [ { \"name\": \"t_path_atlas\", \"image\": " + imageJson + ", \"regions\": " + regionsJson + " } ] }";
        };
        ExpectBadSkin("an absolute image path is refused", "bad_abs.skin.json", atlasSkin("\"/etc/art.png\"", "\"art.json\""), "atlases[0].image", "t_path");
        ExpectBadSkin("a drive letter in the image is refused", "bad_drive.skin.json", atlasSkin("\"C:/art.png\"", "\"art.json\""), "atlases[0].image", "t_path");
        ExpectBadSkin("a drive letter with a backslash is refused", "bad_drive2.skin.json", atlasSkin("\"C:\\\\art.png\"", "\"art.json\""), "atlases[0].image", "t_path");
        ExpectBadSkin("a drive-relative path is refused", "bad_drive3.skin.json", atlasSkin("\"C:art.png\"", "\"art.json\""), "atlases[0].image", "t_path");
        ExpectBadSkin("a UNC image path with backslashes is refused", "bad_unc.skin.json", atlasSkin("\"\\\\\\\\host\\\\share\\\\art.png\"", "\"art.json\""), "atlases[0].image", "t_path");
        ExpectBadSkin("a UNC image path with slashes is refused", "bad_unc2.skin.json", atlasSkin("\"//host/share/art.png\"", "\"art.json\""), "atlases[0].image", "t_path");
        ExpectBadSkin("a device path is refused", "bad_dev.skin.json", atlasSkin("\"\\\\\\\\.\\\\C:\\\\x\"", "\"art.json\""), "atlases[0].image", "t_path");
        ExpectBadSkin("a reserved device name is refused", "bad_con.skin.json", atlasSkin("\"CON\"", "\"art.json\""), "atlases[0].image", "t_path");
        ExpectBadSkin("a reserved device name with an extension in a folder is refused", "bad_nul.skin.json", atlasSkin("\"art/nul.png\"", "\"art.json\""), "atlases[0].image", "t_path");
        ExpectBadSkin("a reserved device name COM1 is refused", "bad_com.skin.json", atlasSkin("\"com1.png\"", "\"art.json\""), "atlases[0].image", "t_path");
        ExpectBadSkin("an absolute regions path is refused", "bad_abs_regions.skin.json", atlasSkin("\"art.png\"", "\"/dev/stdin\""), "atlases[0].regions", "t_path");
        ExpectBadSkin("a UNC regions path is refused", "bad_unc_regions.skin.json", atlasSkin("\"art.png\"", "\"\\\\\\\\host\\\\share\\\\r.json\""), "atlases[0].regions", "t_path");

        // ".." is allowed (the engine's own skins use it); a name that merely contains a device name is fine.
        {
            const fs::path up = g_root / "up";
            WriteFile(up / "art.png", "");
            WriteFile(up / "art.json", kAtlasJson);
            WriteFile(up / "console.png", "");
            WriteFile(up / "skins" / "s.skin.json", SkinText("t_up", "", "[ { \"name\": \"t_up_atlas\", \"image\": \"../art.png\", \"regions\": \"../art.json\" } ]", "{}"));
            UISkinMessages m;
            Check(UISkin_LoadFile(Str(up / "skins" / "s.skin.json"), &m) && m.empty() && UIAtlas_IsRegistered("t_up_atlas"), "an atlas path with .. segments loads");
            WriteFile(up / "skins" / "c.skin.json", SkinText("t_up2", "", "[ { \"name\": \"t_up_atlas2\", \"image\": \"../console.png\", \"regions\": \"../art.json\" } ]", "{}"));
            m.clear();
            Check(UISkin_LoadFile(Str(up / "skins" / "c.skin.json"), &m) && m.empty() && UIAtlas_IsRegistered("t_up_atlas2"), "a file name that only starts with a device name is allowed");
        }

        // A directory is not an atlas image: a warning, the skin registers.
        {
            const fs::path d = g_root / "dirart";
            fs::create_directories(d / "imagedir");
            WriteFile(d / "art.json", kAtlasJson);
            WriteFile(d / "d.skin.json", SkinText("t_dirart", "", "[ { \"name\": \"t_dirart_atlas\", \"image\": \"imagedir\", \"regions\": \"art.json\" } ]", "{}"));
            UISkinMessages m;
            Check(UISkin_LoadFile(Str(d / "d.skin.json"), &m) && Warnings(m) == 1 && HasText(m[0].text, "image file not found") && !UIAtlas_IsRegistered("t_dirart_atlas"),
                  "a folder named as the atlas image is a warning, not an atlas");
        }

        // Saving refuses an atlas path the loader would refuse.
        {
            ScreenTheme theme = MakeDefaultScreenTheme();
            theme.name = "t_save_abs";
            const fs::path file = g_root / "saveabs" / "x.skin.json";
            std::string error;
            const std::string absolute = Str(fs::absolute(g_root / "art" / "art.png"));
            Check(!UISkin_SaveFile(Str(file), theme, "default", { { "t_abs", absolute, "art.json", false } }, &error) && HasText(error, "t_abs") &&
                  HasText(error, "cannot be written") && !fs::exists(file), "saving an absolute atlas path is refused with a message, nothing written");
            Check(!UISkin_SaveFile(Str(file), theme, "default", { { "t_unc", "art.png", "//host/share/r.json", false } }, &error) && HasText(error, "t_unc") && !fs::exists(file),
                  "saving a UNC atlas path is refused");
            Check(UISkin_SaveFile(Str(file), theme, "default", { { "t_rel", "../art/art.png", "../art/art.json", false } }, &error) && fs::exists(file),
                  "saving a relative atlas path with .. works");
        }
    }

    // Colour text: linear 1 is written as 1; numbers do not depend on the C locale.
    {
        ScreenTheme white = MakeDefaultScreenTheme();
        white.name = "t_white";
        white.colors.button.colors.normalFill = Vec4(1.f, 1.f, 1.f, 1.f);
        const fs::path file = g_root / "colour" / "white.skin.json";
        std::string error;
        Check(UISkin_SaveFile(Str(file), white, "default", {}, &error), "a theme with a white colour is saved");
        std::ifstream in(file, std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        Check(HasText(text, "\"button.normalFill\": [1,1,1,1]"), "linear 1 is written as 1");

        // A comma-decimal locale, when the platform has one: files and the field reference keep their dots.
        const std::string plainReference = UISkin_FieldReference();
        const char* current = std::setlocale(LC_ALL, nullptr);
        const std::string previous = current ? current : "C";
        const char* got = std::setlocale(LC_ALL, "de_DE.UTF-8");
        if (!got) got = std::setlocale(LC_ALL, "German");
        char probe[32];
        std::snprintf(probe, sizeof probe, "%g", 0.5);
        if (!got || !std::strchr(probe, ','))
            std::printf("NOTE: no comma-decimal locale available here; the locale check is skipped\n");
        else
        {
            ScreenTheme frac = MakeDefaultScreenTheme();
            UIThemeFields_Apply(frac, Json::parse(R"({ "row.height": 33.5, "text.scale": 1.25, "button.normalFill": [0.1, 0.25, 0.5, 0.75] })"));
            frac.name = "t_locale";
            const fs::path lfile = g_root / "colour" / "locale.skin.json";
            std::string lerror;
            const bool saved = UISkin_SaveFile(Str(lfile), frac, "default", {}, &lerror);
            const bool loadedBack = saved && UISkin_LoadFile(Str(lfile)) && ScreenTheme_FirstDifference(MakeScreenThemeByName("t_locale"), frac, 0.0f).empty();
            const std::string reference = UISkin_FieldReference();
            std::ifstream lin(lfile, std::ios::binary);
            const std::string ltext((std::istreambuf_iterator<char>(lin)), std::istreambuf_iterator<char>());
            std::setlocale(LC_ALL, previous.c_str());
            Check(saved && loadedBack && HasText(ltext, "33.5") && HasText(ltext, "1.25") && !HasText(ltext, "33,5") && reference == plainReference,
                  "a comma-decimal locale (de_DE / German): a theme with fractional values saves and loads, the texts keep their dots, the field reference is unchanged");
        }
        std::setlocale(LC_ALL, previous.c_str());
    }

    // Art reload: an edited image or regions file under the same paths is registered again.
    {
        const fs::path dir = g_root / "artreload";
        auto atlasJson = [](int border, bool withA)
        {
            return std::string("{\"frames\":[") + (withA ? std::string("{\"filename\":\"a\",\"frame\":{\"x\":0,\"y\":0,\"w\":32,\"h\":8},\"border\":[") +
                   std::to_string(border) + ",2,3,4]}," : std::string()) +
                   "{\"filename\":\"b\",\"frame\":{\"x\":32,\"y\":8,\"w\":32,\"h\":8}}],\"meta\":{\"size\":{\"w\":64,\"h\":32}}}";
        };
        WriteFile(dir / "art.png", "one");
        WriteFile(dir / "art.json", atlasJson(1, true));
        const std::string atlas = "[ { \"name\": \"t_ar_atlas\", \"image\": \"art.png\", \"regions\": \"art.json\" } ]";
        const std::string style = "{ \"button.skin.enabled\": true, \"button.skin.atlas\": \"t_ar_atlas\", \"button.skin.region\": \"a\" }";
        WriteFile(dir / "ar.skin.json", SkinText("t_ar", "", atlas, style));
        WriteFile(dir / "ard.skin.json", SkinText("t_ard", "t_ar", "", "{ \"row.gap\": 5 }"));
        UISkinMessages m;
        Check(UISkin_LoadFile(Str(dir / "ar.skin.json"), &m) && UISkin_LoadFile(Str(dir / "ard.skin.json"), &m) && m.empty(), "a skin with art and a skin based on it load");
        UIAtlasRegion region;
        Check(UIAtlas_FindRegion("t_ar_atlas", "a", region) && region.border[0] == 1, "the region has the border of the regions file");
        UISkin_ReloadChanged();   // flushes the one-time errors of the broken files earlier blocks left behind
        Check(UISkin_ReloadChanged(&m) == 0 && m.empty(), "nothing changed: nothing reloaded, art included");

        SetActiveScreenTheme("t_ard");
        int loads = be.loadCalls, destroys = be.destroyCalls;
        WriteFile(dir / "art.json", atlasJson(9, true));
        Touch(dir / "art.json");
        Check(UISkin_ReloadChanged(&m) == 2 && m.empty() && be.loadCalls == loads + 1 && be.destroyCalls == destroys + 1 &&
              UIAtlas_FindRegion("t_ar_atlas", "a", region) && region.border[0] == 9,
              "a changed regions file: the atlas is registered again, the border is the new one, both skins that use it count");
        Check(g_screenTheme.name == "t_ard", "the active theme stays active");
        Check(UISkin_ReloadChanged(&m) == 0 && m.empty(), "the same art is not reloaded twice");

        loads = be.loadCalls;
        UIAtlasRegion before = region;
        WriteFile(dir / "art.png", "two");
        Touch(dir / "art.png");
        Check(UISkin_ReloadChanged(&m) == 2 && be.loadCalls == loads + 1 && UIAtlas_FindRegion("t_ar_atlas", "a", region) && region.texture != before.texture,
              "a changed image: the texture is loaded again and the region has the new texture id");

        // A regions file that is not JSON (an editor half way through a write): the art stays, one warning.
        WriteFile(dir / "art.json", "this is not json");
        Touch(dir / "art.json");
        m.clear();
        loads = be.loadCalls;
        Check(UISkin_ReloadChanged(&m) == 0 && Warnings(m) == 1 && Errors(m) == 0 && be.loadCalls == loads &&
              UIAtlas_FindRegion("t_ar_atlas", "a", region) && region.border[0] == 9, "a regions file that cannot be read: a warning, the registered art stays");
        m.clear();
        Check(UISkin_ReloadChanged(&m) == 0 && m.empty(), "and it is not reported again");

        // A region the new file no longer has: the skin slot warns.
        WriteFile(dir / "art.json", atlasJson(0, false));
        Touch(dir / "art.json");
        m.clear();
        bool named = false;
        for (const auto& x : m) named = named || HasText(x.text, "region 'a'");
        const int count = UISkin_ReloadChanged(&m);
        for (const auto& x : m) named = named || HasText(x.text, "region 'a'");
        Check(count == 2 && named && !UIAtlas_FindRegion("t_ar_atlas", "a", region), "an atlas that lost a region: both skins reload and the slot warns naming the region");
        SetActiveScreenTheme("default");
    }

    // A program that registers an atlas name a skin already registered, with other files: a warning naming both.
    {
        const fs::path dir = g_root / "clash";
        WriteFile(dir / "a.png", "");
        WriteFile(dir / "b.png", "");
        WriteFile(dir / "art.json", kAtlasJson);
        WriteFile(dir / "c.skin.json", SkinText("t_clash", "", "[ { \"name\": \"t_clash_atlas\", \"image\": \"a.png\", \"regions\": \"art.json\" } ]", "{}"));
        Check(UISkin_LoadFile(Str(dir / "c.skin.json")) && UISkin_LastAtlasClash().empty(), "a skin registers its atlas: no clash");
        const bool sameFiles = UIAtlas_Register("t_clash_atlas", Str(dir / "a.png"), Str(dir / "art.json"));
        Check(sameFiles && UISkin_LastAtlasClash().empty(), "the program registering the same files again is no clash");
        const bool other = UIAtlas_Register("t_clash_atlas", Str(dir / "b.png"), Str(dir / "art.json"));
        Check(other && HasText(UISkin_LastAtlasClash(), "t_clash_atlas") && HasText(UISkin_LastAtlasClash(), "c.skin.json") && HasText(UISkin_LastAtlasClash(), "b.png") &&
              HasText(UISkin_LastAtlasClash(), "a.png") && UIAtlas_IsRegistered("t_clash_atlas"),
              "the program registering the skin's atlas name with other files: a warning naming both, the registration goes on");
    }

    // Removed field name: slider.thumbInset is now slider.thumbCenterInset, no alias.
    ExpectBadSkin("the old field name slider.thumbInset is an unknown field", "bad_oldname.skin.json",
                  SkinText("t_oldname", "", "", "{ \"slider.thumbInset\": 5 }"), "slider.thumbInset", "t_oldname");

    // The field reference.
    {
        const std::string text = UISkin_FieldReference();
        size_t lines = 0;
        for (char c : text) lines += c == '\n' ? 1 : 0;
        Check(lines == UIThemeFields().size() && HasText(text, "button.normalFill"), "the field reference has one line per field and names button.normalFill");
    }

    // After the device is created again (UIAtlas_ShutdownAll drops every atlas): ReloadChanged does not bring the art
    // back, loading the folder again does. The guide says so.
    {
        UIAtlas_ShutdownAll();
        UISkinMessages m;
        UISkin_ReloadChanged(&m);
        Check(!UIAtlas_IsRegistered("t_ar_atlas"), "after UIAtlas_ShutdownAll, UISkin_ReloadChanged does not register the skins' atlases again");
        m.clear();
        UISkin_LoadFolder(Str(g_root / "artreload"), &m);
        Check(UIAtlas_IsRegistered("t_ar_atlas"), "UISkin_LoadFolder registers them again");
    }

    // The field reference printed in the guide is the program's own list: the block between the two
    // marker comments of the module's README (its path is the first argument; the engine's runner passes none).
    if (argc > 1)
    {
        std::ifstream in(argv[1], std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::string flat;
        for (char c : text) if (c != '\r') flat += c;
        const size_t begin = flat.find("<!-- field-reference-begin -->"), end = flat.find("<!-- field-reference-end -->");
        std::string block;
        if (begin != std::string::npos && end != std::string::npos && begin < end)
        {
            const size_t open = flat.find("```\n", begin);
            const size_t start = open == std::string::npos ? open : open + 4;
            const size_t close = start == std::string::npos ? start : flat.find("```", start);
            if (close != std::string::npos && close < end)
                block = flat.substr(start, close - start);
        }
        Check(!block.empty() && block == UISkin_FieldReference(), "the field reference in the guide equals UISkin_FieldReference()");
    }
    else
        std::printf("NOTE: no README path given; the field reference of the guide is not compared\n");

    std::printf("UI skin file tests: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
