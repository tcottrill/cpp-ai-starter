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
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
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
    int loadCalls = 0;
    std::vector<std::string> paths;
    UITextureId next = 100;
    bool Load(const std::string& pngPath, bool, UITextureId& outId, int& outW, int& outH) override
    {
        ++loadCalls;
        paths.push_back(pngPath);
        outId = next++;
        outW = 64;
        outH = 32;
        return true;
    }
    void Destroy(UITextureId) override {}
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

int main()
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

        Check(!UISkin_SaveFile(Str(g_root / "saved" / "x.skin.json"), second, "t_no_such_base", {}, &error) && !error.empty(), "an unknown base is refused");
        second.name = "default";
        Check(!UISkin_SaveFile(Str(g_root / "saved" / "x.skin.json"), second, "default", {}, &error) && !error.empty(), "a skin cannot be saved as its own base");
        Check(!fs::exists(g_root / "saved" / "x.skin.json"), "a refused save writes nothing");
    }

    // Round trip of every member of every theme the core registers.
    {
        double largest = 0.0;
        bool numbersExact = true, allInRange = true, loadedAll = true, membersEqual = true;
        // The three registered themes, and one with arbitrary values that no 8-bit hex or short number holds.
        ScreenTheme arbitrary = MakeDefaultScreenTheme();
        UIThemeFields_Apply(arbitrary, Json::parse(R"({
            "text.scale": 1.2345679, "row.height": 33.333333, "tooltip.maxWidth": 301.37, "slider.thumbInset": 0.1,
            "button.normalFill": [0.123456789, 0.987654321, 0.0000123, 0.3333333], "panel.normalBorder": [0.001, 0.5, 0.999, 0.123456]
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

    // The field reference.
    {
        const std::string text = UISkin_FieldReference();
        size_t lines = 0;
        for (char c : text) lines += c == '\n' ? 1 : 0;
        Check(lines == UIThemeFields().size() && HasText(text, "button.normalFill"), "the field reference has one line per field and names button.normalFill");
    }

    std::printf("UI skin file tests: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
