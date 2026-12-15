// SPDX-License-Identifier: MIT
// Native test for the UI atlas cache against a fake UITextureBackend.
// No GPU and no texture class.
#include "ui_atlas_cache.h"

#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

static int failures = 0;
static void Check(bool ok, const char* name)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok) ++failures;
}

struct FakeBackend : UITextureBackend
{
    bool flipped = false;
    bool loadResult = true;
    int loadCalls = 0;
    std::vector<UITextureId> destroyed;
    UITextureId next = 100;
    std::string lastPath;
    bool lastNearest = false;

    bool Load(const std::string& pngPath, bool nearest,
              UITextureId& outId, int& outW, int& outH) override
    {
        ++loadCalls;
        lastPath = pngPath;
        lastNearest = nearest;
        if (!loadResult) return false;
        outId = next++;
        outW = 64;
        outH = 32;
        return true;
    }
    void Destroy(UITextureId id) override { destroyed.push_back(id); }
    bool FlippedV() const override { return flipped; }
};

static const char* kJson =
    "{\"frames\":[{\"filename\":\"a\",\"frame\":{\"x\":0,\"y\":0,\"w\":32,\"h\":8}},"
    "{\"filename\":\"b\",\"frame\":{\"x\":32,\"y\":8,\"w\":32,\"h\":8}}],"
    "\"meta\":{\"size\":{\"w\":64,\"h\":32}}}";

static void WriteFile(const char* path, const char* text)
{
    std::ofstream f(path, std::ios::binary);
    f << text;
}

int main()
{
    WriteFile("atlas_test.json", kJson);

    // No backend installed.
    UIAtlas_SetTextureBackend(nullptr);
    Check(!UIAtlas_Register("x", "atlas_test.png", "atlas_test.json", UIATLAS_FILTER_LINEAR),
          "register without a backend returns false");
    Check(!UIAtlas_IsRegistered("x"), "nothing registered without a backend");

    FakeBackend be;
    UIAtlas_SetTextureBackend(&be);

    // Missing JSON: Load is never called.
    Check(!UIAtlas_Register("m", "atlas_test.png", "atlas_missing.json", UIATLAS_FILTER_LINEAR),
          "missing JSON returns false");
    Check(be.loadCalls == 0, "missing JSON does not call Load");

    // Load failure.
    be.loadResult = false;
    Check(!UIAtlas_Register("f", "atlas_test.png", "atlas_test.json", UIATLAS_FILTER_LINEAR),
          "Load failure returns false");
    UIAtlasRegion r;
    Check(be.loadCalls == 1, "Load was attempted once");
    Check(!UIAtlas_FindRegion("f", "a", r), "no region after Load failure");
    be.loadResult = true;

    // Success, GL-style flipped V.
    be.flipped = true;
    Check(UIAtlas_Register("g", "atlas_test.png", "atlas_test.json", UIATLAS_FILTER_NEAREST),
          "register succeeds (flipped)");
    Check(be.lastPath == "atlas_test.png", "full png path passed to Load");
    Check(be.lastNearest, "nearest filter passed to Load");
    Check(UIAtlas_FindRegion("g", "b", r), "region found (flipped)");
    Check(r.texture == 100, "region carries the backend id");
    Check(r.uv.y > r.uv.w, "flipped V gives uv.y > uv.w");

    // Success, Vulkan-style.
    be.flipped = false;
    Check(UIAtlas_Register("v", "atlas_test.png", "atlas_test.json", UIATLAS_FILTER_LINEAR),
          "register succeeds (unflipped)");
    Check(!be.lastNearest, "linear filter passed to Load");
    UIAtlasRegion rv;
    Check(UIAtlas_FindRegion("v", "b", rv), "region found (unflipped)");
    Check(rv.uv.y < rv.uv.w, "unflipped V gives uv.y < uv.w");
    Check(rv.texture == 101, "second atlas has its own id");

    // Region names: sorted, empty for an unknown atlas.
    {
        const std::vector<std::string> names = UIAtlas_RegionNames("v");
        Check(names.size() == 2 && names[0] == "a" && names[1] == "b", "RegionNames lists every region, sorted");
        Check(UIAtlas_RegionNames("nope").empty(), "RegionNames of an unknown atlas is empty");
    }

    // Shutdown destroys once per atlas.
    be.destroyed.clear();
    UIAtlas_ShutdownAll();
    Check(be.destroyed.size() == 2, "ShutdownAll destroys once per atlas");
    Check(!UIAtlas_IsRegistered("g") && !UIAtlas_IsRegistered("v"), "cache empty after shutdown");
    UIAtlas_SetTextureBackend(nullptr);

    std::remove("atlas_test.json");
    std::printf("UI atlas tests: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
