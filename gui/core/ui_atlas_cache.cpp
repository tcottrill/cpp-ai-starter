// SPDX-License-Identifier: MIT
// ui_atlas_cache.cpp
//
// Implementation of the UI atlas cache declared in ui_atlas_cache.h.
//
// File-static state
// -----------------
// A single std::unordered_map<std::string, AtlasEntry> (s_atlases) owns all
// live atlases for the process lifetime. Each AtlasEntry owns:
//   - UITextureId                                  -- the GPU texture handle
//   - std::unordered_map<std::string, UIAtlasRegion> -- per-region UV data
//
// Atlas dimensions (needed for UV math)
// --------------------------------------
// Aseprite JSON always emits a "meta" object with "size": {"w": N, "h": N}.
// We read those fields first. If they are absent or zero we log a warning and
// refuse to register rather than silently producing wrong UVs. Every
// well-formed Aseprite export includes "meta.size", so requiring it is safe
// and simpler than asking the backend for the loaded size.
//
// Texture backend
// ---------------
// Loading and freeing textures goes through the UITextureBackend the host
// installs (UIAtlas_SetTextureBackend). The cache knows no graphics API; the
// only backend fact it uses is FlippedV(), which says whether the loaded image
// has row 0 at v = 1.
//
// Aseprite JSON shapes
// --------------------
// Aseprite can emit "frames" as a JSON array or as a JSON object (key =
// filename). We handle both.
//
// ASCII-only comments.

#include "ui_atlas_cache.h"

#include <algorithm>
#include <fstream>
#include <memory>
#include <string>
#include <unordered_map>

#include "json.hpp"

#include "sys_log.h"

using json = nlohmann::json;

// =============================================================================
// Internal types
// =============================================================================

// One registered atlas: the GPU texture and a map of region name -> UV data.
struct AtlasEntry
{
    UITextureId                                    tex = 0;
    std::unordered_map<std::string, UIAtlasRegion> regions;
};

// =============================================================================
// File-static state
// =============================================================================

// All live atlases. Access is single-threaded (game thread only); no locking.
static std::unordered_map<std::string, AtlasEntry> s_atlases;

// Directory prefix prepended to both pngPath and jsonPath inside
// UIAtlas_Register. Empty string means "no prefix" (legacy behavior:
// caller-supplied paths are used verbatim). Set with
// UIAtlas_SetPath.
static std::string s_uiAtlasPath;

// Installed by the host; not owned.
static UITextureBackend* s_backend = nullptr;
static UIAtlasReplaceHook s_replaceHook = nullptr;

// =============================================================================
// Internal helpers
// =============================================================================

// Destroy the GPU resources for a single entry through the backend.
static void DestroyEntry(AtlasEntry& entry)
{
    if (entry.tex && s_backend)
        s_backend->Destroy(entry.tex);
    entry.tex = 0;
    entry.regions.clear();
}

// Parse a single frame object from the Aseprite JSON, compute UV rect, and
// insert it into the region map. atlasW/atlasH are the pixel dims of the full
// atlas texture (from meta.size). tex is the atlas texture id (stored in cache).
//
// flipV: when true, invert the V coordinates (1.0 - v) to compensate for
// the GL path's stbi_set_flip_vertically_on_load(true), which uploads the
// texture upside-down relative to JSON atlas coords. VK loads with
// flipY=false and does NOT need this compensation; the backend reports which
// via FlippedV(). The compensation is
// vT = 1.0f - vT, vB = 1.0f - vB.
static void ParseAndInsertFrame(
    const std::string& regionName,
    const json&        frameObj,
    float              atlasW,
    float              atlasH,
    UITextureId        tex,
    bool               flipV,
    std::unordered_map<std::string, UIAtlasRegion>& out)
{
    // The "frame" sub-object holds x, y, w, h in pixels.
    const auto& f = frameObj["frame"];
    float x = f["x"].get<float>();
    float y = f["y"].get<float>();
    float w = f["w"].get<float>();
    float h = f["h"].get<float>();

    float v0 = y           / atlasH;
    float v1 = (y + h)     / atlasH;
    if (flipV)
    {
        // After GL's stbi_set_flip_vertically_on_load(true), the JSON region
        // top (y=0) is at GL texture v=1 and the JSON region bottom (y=H)
        // is at GL texture v=0. So the v that samples the region TOP is
        // 1 - v0 (the LARGER value), and the v that samples the region
        // BOTTOM is 1 - v1 (the SMALLER value).
        //
        // The UI sprite renderer's vertex layout (ui_renderer_*.cpp
        // DrawSpriteRect) puts cmd.uv.y at the TOP of the screen quad and
        // cmd.uv.w at the BOTTOM. So we store the "samples region top" v
        // (the LARGER value in flipped GL space) at uv.y / v0, and the
        // smaller value at uv.w / v1. We deliberately do NOT swap them
        // back to v0 < v1 -- the prior "preserve v0 < v1" version stored
        // the smaller value at uv.y and rendered upside-down.
        //
        // The convention is vT = 1 - vT, vB = 1 - vB; the LARGER value ends up
        // assigned to the TL corner.
        //
        // For 9-slice (AddNinePatch in ui_draw.h), vH = uv.w - uv.y is
        // negative on this path, which means each cell's sub-UV has
        // sv1 < sv0. AddNinePatch's emit lambda accepts that direction
        // (only rejects truly zero-area cells) so the cell-to-source
        // mapping stays correct.
        v0 = 1.0f - v0;   // LARGER (region top in flipped GL texture)
        v1 = 1.0f - v1;   // SMALLER (region bottom)
    }

    UIAtlasRegion region;
    region.texture  = tex;
    region.pxWidth  = static_cast<int>(w);
    region.pxHeight = static_cast<int>(h);
    region.uv = Vec4(
        x           / atlasW,   // u0
        v0,                     // v0
        (x + w)     / atlasW,   // u1
        v1                      // v1
    );

    // Optional 9-slice border. Authored as an array on the frame entry:
    //   "border": [L, T, R, B]
    // in ATLAS pixels (not target pixels). Absent / malformed = all zeros,
    // which makes the region behave as a plain stretched sprite when fed
    // to AddNinePatch (and is the only sensible default).
    if (frameObj.contains("border") && frameObj["border"].is_array() &&
        frameObj["border"].size() == 4)
    {
        try
        {
            for (int i = 0; i < 4; ++i)
            {
                int v = frameObj["border"][i].get<int>();
                if (v < 0) v = 0;
                region.border[i] = v;
            }
        }
        catch (const json::exception&)
        {
            // Leave zeroed on parse failure; the rest of the region is fine.
            region.border[0] = region.border[1] = 0;
            region.border[2] = region.border[3] = 0;
        }
    }

    out[regionName] = region;
}

// =============================================================================
// Public API
// =============================================================================

void UIAtlas_SetTextureBackend(UITextureBackend* backend)
{
    s_backend = backend;
}

void UIAtlas_SetReplaceHook(UIAtlasReplaceHook hook)
{
    s_replaceHook = hook;
}

bool UIAtlas_HasTextureBackend()
{
    return s_backend != nullptr;
}

// -----------------------------------------------------------------------------

bool UIAtlas_Register(const std::string& atlasName,
                      const std::string& pngPath_in,
                      const std::string& jsonPath_in,
                      UIAtlasFilter      filter)
{
    const bool nearestFilter = (filter == UIATLAS_FILTER_NEAREST);

    if (!s_backend)
    {
        LOG_ERROR("UIAtlas: no texture backend installed -- cannot register '%s'",
                  atlasName.c_str());
        return false;
    }

    // Resolve the on-disk paths by prepending the configured directory.
    // Empty s_uiAtlasPath means "no prefix" (legacy behavior).
    const std::string pngPath  = s_uiAtlasPath.empty()
                                 ? pngPath_in
                                 : (s_uiAtlasPath + pngPath_in);
    const std::string jsonPath = s_uiAtlasPath.empty()
                                 ? jsonPath_in
                                 : (s_uiAtlasPath + jsonPath_in);

    // ------------------------------------------------------------------
    // Step 1: If an atlas with this name already exists, tear it down.
    // ------------------------------------------------------------------
    auto existingIt = s_atlases.find(atlasName);
    if (existingIt != s_atlases.end())
    {
        if (s_replaceHook)
            s_replaceHook(atlasName, pngPath, jsonPath);
        LOG_INFO("UIAtlas: re-registering '%s' -- destroying previous entry",
                 atlasName.c_str());
        DestroyEntry(existingIt->second);
        s_atlases.erase(existingIt);
    }

    // ------------------------------------------------------------------
    // Step 2: Parse the JSON first so we can get atlas dims before we
    // bother allocating GPU memory. Fail fast if the file is missing.
    // ------------------------------------------------------------------
    std::ifstream jsonStream(jsonPath);
    if (!jsonStream.is_open())
    {
        LOG_ERROR("UIAtlas: could not open JSON '%s' for atlas '%s'",
                  jsonPath.c_str(), atlasName.c_str());
        return false;
    }

    json j;
    try
    {
        j = json::parse(jsonStream);
    }
    catch (const json::exception& ex)
    {
        LOG_ERROR("UIAtlas: JSON parse error in '%s': %s",
                  jsonPath.c_str(), ex.what());
        return false;
    }

    // ------------------------------------------------------------------
    // Step 3: Read atlas pixel dims from meta.size. We require this field
    // rather than falling back to the texture's internal dims, because
    // the backend-reported size may not be available on every path.
    // Aseprite always emits meta.size.
    // ------------------------------------------------------------------
    float atlasW = 0.0f;
    float atlasH = 0.0f;
    try
    {
        atlasW = static_cast<float>(j["meta"]["size"]["w"].get<int>());
        atlasH = static_cast<float>(j["meta"]["size"]["h"].get<int>());
    }
    catch (const json::exception&)
    {
        // Field absent -- not a fatal JSON error, but we cannot do UV math.
        atlasW = 0.0f;
        atlasH = 0.0f;
    }

    if (atlasW <= 0.0f || atlasH <= 0.0f)
    {
        LOG_ERROR("UIAtlas: JSON '%s' is missing valid meta.size (got %.0fx%.0f)."
                  " Cannot compute UVs for atlas '%s'.",
                  jsonPath.c_str(), atlasW, atlasH, atlasName.c_str());
        return false;
    }

    // ------------------------------------------------------------------
    // Step 4: Verify there is a "frames" field with at least one entry.
    // ------------------------------------------------------------------
    if (!j.contains("frames") || j["frames"].empty())
    {
        LOG_ERROR("UIAtlas: JSON '%s' has no parseable frames for atlas '%s'",
                  jsonPath.c_str(), atlasName.c_str());
        return false;
    }

    // ------------------------------------------------------------------
    // Step 5: Load the texture.
    // ------------------------------------------------------------------
    UITextureId texId = 0;
    int         texW  = 0;
    int         texH  = 0;
    const bool  texOk = s_backend->Load(pngPath, nearestFilter, texId, texW, texH);

    if (!texOk)
    {
        LOG_ERROR("UIAtlas: failed to load texture '%s' for atlas '%s'",
                  pngPath.c_str(), atlasName.c_str());
        // The backend cleans up after a failed Load.
        return false;
    }

    // ------------------------------------------------------------------
    // Step 6: Parse frames and build the region map.
    // The id is stored in each region; ownership stays with AtlasEntry.
    // ------------------------------------------------------------------
    std::unordered_map<std::string, UIAtlasRegion> regions;

    // The GL path uploads atlas textures upside-down relative to JSON atlas
    // coords (stbi_set_flip_vertically_on_load(true)). The sprite renderer
    // compensates with vT = 1.0f - vT; the UI atlas does
    // the same compensation by passing flipV=true to ParseAndInsertFrame when
    // the backend reports FlippedV(). VK loads with flipY=false, no flip.
    const bool flipV = s_backend->FlippedV();

    // Aseprite (and TexturePacker) can emit "frames" as a JSON array
    // or as a JSON object keyed by filename. Handle both shapes.
    try
    {
        if (j["frames"].is_array())
        {
            for (const auto& frameEntry : j["frames"])
            {
                std::string name = frameEntry["filename"].get<std::string>();
                ParseAndInsertFrame(name, frameEntry, atlasW, atlasH,
                                    texId, flipV, regions);
            }
        }
        else
        {
            // Object form: each key is the region name, value is the frame desc.
            for (auto it = j["frames"].begin(); it != j["frames"].end(); ++it)
            {
                ParseAndInsertFrame(it.key(), it.value(), atlasW, atlasH,
                                    texId, flipV, regions);
            }
        }
    }
    catch (const json::exception& ex)
    {
        LOG_ERROR("UIAtlas: error reading frames in '%s': %s",
                  jsonPath.c_str(), ex.what());
        s_backend->Destroy(texId);
        return false;
    }

    if (regions.empty())
    {
        LOG_ERROR("UIAtlas: no valid regions parsed from '%s' for atlas '%s'",
                  jsonPath.c_str(), atlasName.c_str());
        s_backend->Destroy(texId);
        return false;
    }

    // ------------------------------------------------------------------
    // Step 7: Commit to the cache.
    // ------------------------------------------------------------------
    AtlasEntry entry;
    entry.tex     = texId;
    entry.regions = std::move(regions);

    int regionCount = static_cast<int>(entry.regions.size());
    s_atlases[atlasName] = std::move(entry);

    LOG_INFO("UIAtlas: registered '%s' with %d regions from %s",
             atlasName.c_str(), regionCount, pngPath.c_str());
    return true;
}

// -----------------------------------------------------------------------------

bool UIAtlas_FindRegion(const std::string& atlasName,
                        const std::string& regionName,
                        UIAtlasRegion&     out)
{
    auto atlasIt = s_atlases.find(atlasName);
    if (atlasIt == s_atlases.end())
        return false;

    auto regionIt = atlasIt->second.regions.find(regionName);
    if (regionIt == atlasIt->second.regions.end())
        return false;

    out = regionIt->second;
    return true;
}

// -----------------------------------------------------------------------------

std::vector<std::string> UIAtlas_RegionNames(const std::string& atlasName)
{
    std::vector<std::string> names;
    auto atlasIt = s_atlases.find(atlasName);
    if (atlasIt == s_atlases.end())
        return names;
    names.reserve(atlasIt->second.regions.size());
    for (const auto& entry : atlasIt->second.regions)
        names.push_back(entry.first);
    std::sort(names.begin(), names.end());
    return names;
}

// -----------------------------------------------------------------------------

bool UIAtlas_IsRegistered(const std::string& atlasName)
{
    return s_atlases.find(atlasName) != s_atlases.end();
}

// -----------------------------------------------------------------------------

void UIAtlas_ShutdownAll()
{
    for (auto& kv : s_atlases)
    {
        DestroyEntry(kv.second);
    }
    s_atlases.clear();

    LOG_INFO("UIAtlas: all atlases destroyed");
}

// -----------------------------------------------------------------------------

void UIAtlas_SetPath(const std::string& path)
{
    s_uiAtlasPath = path;
}

// -----------------------------------------------------------------------------

const std::string& UIAtlas_GetPath()
{
    return s_uiAtlasPath;
}
