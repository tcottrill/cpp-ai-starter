// SPDX-License-Identifier: MIT
// ui_atlas_cache.h
//
// Process-wide cache for sprite-atlas style assets: a PNG texture paired with
// an Aseprite-format JSON that names rectangular regions within it. Clients
// register an atlas once (by name) and then look up individual regions by name
// to get an opaque texture id and normalized UV rect suitable for passing to a
// textured-quad draw call.
//
// Lifetime: spans the host's start-up through its shutdown. UIAtlas_ShutdownAll()
// must be called at shutdown BEFORE VK_Shutdown / DeleteGLContext so that the texture
// backend can still reach the live Vulkan device.
//
// The cache does not know about GL or Vulkan: textures are loaded and destroyed
// through a UITextureBackend that the host installs.
//
// ASCII-only comments.

#pragma once
#ifndef UI_ATLAS_CACHE_H
#define UI_ATLAS_CACHE_H

#include <string>
#include <vector>

#include "MathUtils.h"
#include "ui_draw.h"      // UITextureId

// -----------------------------------------------------------------------------
// UIAtlasFilter
// Sampler filter mode applied to the atlas texture at registration time.
//   LINEAR  : bilinear sampling. Default. Smooth interpolation; best for
//             button skins, icons, and any art designed for sub-pixel scaling.
//   NEAREST : nearest-neighbor sampling. Use for pixel-art UI where you want
//             crisp authored texels regardless of on-screen size.
// -----------------------------------------------------------------------------
enum UIAtlasFilter
{
    UIATLAS_FILTER_LINEAR  = 0,
    UIATLAS_FILTER_NEAREST = 1
};

using Vec4 = aae::math::vec4;

// -----------------------------------------------------------------------------
// UIAtlasRegion
//
// A resolved region inside a registered atlas. The texture id is owned by the
// cache; callers must not destroy it. Valid as long as the atlas itself
// remains registered. UV coords are normalized [0..1] for the atlas texture,
// packed as (u0, v0, u1, v1).
// -----------------------------------------------------------------------------
struct UIAtlasRegion
{
    UITextureId texture = 0;                    // owned by cache -- do not destroy
    Vec4       uv       = Vec4(0.0f, 0.0f, 1.0f, 1.0f);  // (u0, v0, u1, v1)
    int        pxWidth  = 0;
    int        pxHeight = 0;

    // Optional 9-slice border in ATLAS pixels: { left, top, right, bottom }.
    // Populated from a per-frame "border":[L,T,R,B] array in the atlas JSON
    // if present, zeroed otherwise. Consumers can opt into 9-slice rendering
    // by reading this and passing it to UIDrawList::AddNinePatch. All four
    // values are non-negative; sum on each axis must be < pxWidth/pxHeight
    // or AddNinePatch will scale them down at draw time.
    int        border[4] = { 0, 0, 0, 0 };
};

// -----------------------------------------------------------------------------
// UITextureBackend
//
// What the host provides so the cache can load and free GPU textures without
// knowing the graphics API.
// -----------------------------------------------------------------------------
struct UITextureBackend
{
    virtual ~UITextureBackend() = default;
    // Returns false on failure. nearest selects point filtering. Colour is sRGB.
    virtual bool Load(const std::string& pngPath, bool nearest,
                      UITextureId& outId, int& outW, int& outH) = 0;
    virtual void Destroy(UITextureId id) = 0;
    // True when image row 0 is at v = 1 (the usual OpenGL upload convention).
    virtual bool FlippedV() const = 0;
};

// Installs the backend used by UIAtlas_Register / UIAtlas_ShutdownAll. Not
// owned; null clears. Atlases already registered are destroyed through the
// backend that is installed when UIAtlas_ShutdownAll runs.
void UIAtlas_SetTextureBackend(UITextureBackend* backend);

// True when a texture backend is installed (UIAtlas_Register needs one).
bool UIAtlas_HasTextureBackend();

// -----------------------------------------------------------------------------
// UIAtlas_Register
//
// Loads pngPath as a texture (via the installed UITextureBackend) and parses jsonPath for region
// definitions. Registers all regions under atlasName for later lookup.
//
// Returns false if either file fails to load, if the JSON is malformed, or if
// no parseable frames are found; the atlas is fully rolled back in that case
// (no partial registration). Logs a clear error on every failure path.
//
// Re-registering the same name destroys the previous registration first
// (GPU resources are freed before the new ones are created).
//
// Path convention: pass paths relative to the working directory the program runs
// from. Skin assets under data\ should be passed as
// "data/skin_default.png" and "data/skin_default.json".
// -----------------------------------------------------------------------------
bool UIAtlas_Register(const std::string& atlasName,
                      const std::string& pngPath,
                      const std::string& jsonPath,
                      UIAtlasFilter      filter = UIATLAS_FILTER_LINEAR);

// -----------------------------------------------------------------------------
// UIAtlas_SetReplaceHook
//
// A layer above the cache (the skin loader) can learn that an atlas name that is
// already registered is being registered again: the hook is called, before the
// old entry is destroyed, with the name and the file paths as the cache will open
// them (the path prefix already applied). It only observes; the registration goes
// on as before. Null clears.
// -----------------------------------------------------------------------------
using UIAtlasReplaceHook = void (*)(const std::string& atlasName, const std::string& pngPath, const std::string& jsonPath);
void UIAtlas_SetReplaceHook(UIAtlasReplaceHook hook);

// -----------------------------------------------------------------------------
// UIAtlas_SetPath / UIAtlas_GetPath
//
// Configure the directory where UIAtlas_Register looks for atlas JSON +
// PNG pairs. The default is empty (no prefix); a host that keeps its UI atlases in one
// folder sets it once at start-up.
//
// Empty path means "no prefix": callers pass the file paths through
// verbatim, preserving legacy behavior. When non-empty, the configured
// path is prepended to both the pngPath and jsonPath arguments inside
// UIAtlas_Register. The caller is responsible for the trailing slash.
// -----------------------------------------------------------------------------
void               UIAtlas_SetPath(const std::string& path);
const std::string& UIAtlas_GetPath();

// -----------------------------------------------------------------------------
// UIAtlas_FindRegion
//
// Look up a named region within a named atlas. Region names come from the
// "filename" field in the Aseprite JSON. Fills out and returns true on hit;
// returns false and leaves out unchanged on miss.
// -----------------------------------------------------------------------------
bool UIAtlas_FindRegion(const std::string& atlasName,
                        const std::string& regionName,
                        UIAtlasRegion&     out);

// -----------------------------------------------------------------------------
// UIAtlas_RegionNames
//
// The names of every region of a registered atlas, sorted. Empty when the atlas
// is not registered. For tools that offer a pick list of regions.
// -----------------------------------------------------------------------------
std::vector<std::string> UIAtlas_RegionNames(const std::string& atlasName);

// -----------------------------------------------------------------------------
// UIAtlas_IsRegistered
//
// Returns true if atlasName is currently in the cache.
// -----------------------------------------------------------------------------
bool UIAtlas_IsRegistered(const std::string& atlasName);

// -----------------------------------------------------------------------------
// UIAtlas_ShutdownAll
//
// Destroys all GPU resources for every registered atlas and clears the cache.
// Must be called at shutdown BEFORE VK_Shutdown / DeleteGLContext so that
// the backend can reach the live Vulkan device. Safe to call multiple times
// (the second call is a no-op because the map is empty).
// -----------------------------------------------------------------------------
void UIAtlas_ShutdownAll();

#endif // UI_ATLAS_CACHE_H
