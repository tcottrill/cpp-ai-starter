// SPDX-License-Identifier: MIT
// -----------------------------------------------------------------------------
// sprite_anim_manager.cpp
//
// Implementation of SpriteAnimManager. The core of it is the Aseprite loader,
// which reads an Aseprite JSON spritesheet export and builds SpriteAnimData
// objects from the frameTags block.
//
// This file knows nothing about a renderer. Sprite ids come from the lookup
// the caller passes to the loader; drawing is the caller's, from
// GetDrawState().
//
// JSON parsing uses nlohmann json, included as "json.hpp" (in this repository
// the file is gui/third_party/json.hpp; put that folder, or the program's own
// copy, on the include path).
//
// Logging goes through sys_log ("sys_log.h" on the include path). Define
// SPRITE_ANIM_NO_LOG to build without it: the log lines then compile to
// nothing.
// -----------------------------------------------------------------------------

#include "sprite_anim_manager.h"

#if defined(SPRITE_ANIM_NO_LOG)
namespace sprite_anim_detail {
template <class... Args>
inline void NoLog(const Args&...) {}
} // namespace sprite_anim_detail
#ifndef LOG_INFO
#define LOG_INFO(...)  sprite_anim_detail::NoLog(__VA_ARGS__)
#endif
#ifndef LOG_WARN
#define LOG_WARN(...)  sprite_anim_detail::NoLog(__VA_ARGS__)
#endif
#ifndef LOG_ERROR
#define LOG_ERROR(...) sprite_anim_detail::NoLog(__VA_ARGS__)
#endif
#else
#include "sys_log.h"
#endif

#include <algorithm>
#include <exception>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <utility>

#include "json.hpp"

// ordered_json keeps object members in file order. The hash form of "frames"
// depends on it: frame tags refer to frames by position, and a sorted map
// would put "hero 10" before "hero 2".
using json = nlohmann::ordered_json;

namespace sprite_anim {

// -----------------------------------------------------------------------------
// Helpers
// -----------------------------------------------------------------------------

static std::string PathText(const std::filesystem::path& p)
{
    const auto u8 = p.generic_u8string();   // char in C++17, char8_t in C++20
    return std::string(u8.begin(), u8.end());
}

static std::string StripPathAndExtension(const std::string& s)
{
    size_t slash = s.find_last_of("/\\");
    std::string base = (slash == std::string::npos) ? s : s.substr(slash + 1);
    size_t dot = base.find_last_of('.');
    if (dot != std::string::npos)
        base = base.substr(0, dot);
    return base;
}

static AnimDirection ParseDirection(const std::string& dir)
{
    if (dir == "reverse")
        return AnimDirection::Reverse;
    if (dir == "pingpong")
        return AnimDirection::PingPong;
    return AnimDirection::Forward;
}

static void RebuildAnimNamesCache(const std::unordered_map<std::string, std::shared_ptr<SpriteAnimData>>& lib, std::vector<std::string>& cache) {
    cache.clear();
    cache.reserve(lib.size());
    for (const auto& pair : lib) {
        cache.push_back(pair.first);
    }
    // The map's order differs between standard libraries; sorted is the same
    // everywhere.
    std::sort(cache.begin(), cache.end());
}

namespace {

struct RawFrame {
    std::string name;
    float       duration;
    int         spriteId;
};

struct RawSliceKey {
    int  frame;
    int  x, y, w, h;
    Vec2 pivot;
    bool hasPivot;
};

struct RawSlice {
    std::string name;
    std::vector<RawSliceKey> keys;
};

// Adds the slice keys that matter to an animation made of sheet frames
// from..to. A key holds until the next key of its slice, so the key in effect
// at `from` (the latest one at or before it) is carried in as frame 0; keys
// after `from` keep their place. A slice whose first key is after `to` adds
// nothing.
void AppendSlices(const std::vector<RawSlice>& rawSlices, int from, int to, SpriteAnimData& data)
{
    auto emit = [&](const RawSlice& rs, const RawSliceKey& key, int animFrame) {
        AnimSlice as;
        as.name       = rs.name;
        as.frameIndex = animFrame;
        as.x = key.x;  as.y = key.y;
        as.w = key.w;  as.h = key.h;
        as.pivot    = key.pivot;
        as.hasPivot = key.hasPivot;
        data.slices.push_back(as);
    };

    for (const RawSlice& rs : rawSlices) {
        const RawSliceKey* carried = nullptr;
        for (const RawSliceKey& key : rs.keys) {
            if (key.frame <= from && (!carried || key.frame >= carried->frame))
                carried = &key;
        }
        if (carried)
            emit(rs, *carried, 0);
        for (const RawSliceKey& key : rs.keys) {
            if (key.frame > from && key.frame <= to)
                emit(rs, key, key.frame - from);
        }
    }
}

const int kRepeatForEver = -1;

// Aseprite's per-tag "repeat". Absent, "0" or 0 is for ever (kRepeatForEver).
// A count is a string such as "3", or a number from other exporters. Text
// that is not a count gives 0, which SpriteAnimData reads as "once".
int ParseRepeat(const json& tag)
{
    if (!tag.contains("repeat"))
        return kRepeatForEver;
    const json& r = tag.at("repeat");
    if (r.is_number_integer()) {
        const long long n = r.get<long long>();
        return n > 0 ? (int)std::min<long long>(n, 1000000) : kRepeatForEver;
    }
    if (r.is_string()) {
        const std::string s = r.get<std::string>();
        if (s.empty() || s == "infinite")
            return kRepeatForEver;
        long long n = 0;
        for (char c : s) {
            if (c < '0' || c > '9')
                return 0;
            n = std::min<long long>(n * 10 + (c - '0'), 1000000);
        }
        return n > 0 ? (int)n : kRepeatForEver;
    }
    return kRepeatForEver;
}

// Builds the animations of one parsed document into `out`. Returns the number
// of animations, 0 when the document has no frames. Throws a json exception
// when a member has the wrong type; the caller turns that into a failed load.
int BuildAnimations(const json& j,
                    const SpriteAnimManager::SpriteIdLookup& lookup,
                    const std::string& sourceName,
                    std::vector<std::shared_ptr<SpriteAnimData>>& out)
{
    if (!j.is_object()) {
        LOG_ERROR("SpriteAnimManager: %s is not a JSON object", sourceName.c_str());
        return 0;
    }

    // -- Build a flat list of per-frame info from the "frames" array/object --

    std::vector<RawFrame> rawFrames;
    int unresolved = 0;

    auto parseRawFrame = [&](const std::string& filename, const json& frameData)
    {
        if (!frameData.is_object())
            throw std::runtime_error("an entry of \"frames\" is not an object");

        RawFrame rf;
        rf.name = StripPathAndExtension(filename);

        // Aseprite stores duration in milliseconds.
        if (frameData.contains("duration")) {
            rf.duration = frameData.at("duration").get<float>() / 1000.0f;
        } else {
            rf.duration = 0.1f;
        }

        // Resolve sprite ID through the caller's lookup; without one the id
        // is the frame's position in the sheet.
        if (lookup) {
            rf.spriteId = lookup(rf.name);
            if (rf.spriteId < 0)
                unresolved++;
        } else {
            rf.spriteId = (int)rawFrames.size();
        }

        rawFrames.push_back(rf);
    };

    if (j.contains("frames")) {
        const json& framesJson = j.at("frames");
        if (framesJson.is_array()) {
            for (const auto& f : framesJson) {
                std::string fn = f.value("filename", "");
                parseRawFrame(fn, f);
            }
        } else if (framesJson.is_object()) {
            for (auto it = framesJson.begin(); it != framesJson.end(); ++it) {
                parseRawFrame(it.key(), it.value());
            }
        }
    }

    if (rawFrames.empty()) {
        LOG_ERROR("SpriteAnimManager: no frames found in %s", sourceName.c_str());
        return 0;
    }

    LOG_INFO("SpriteAnimManager: %d raw frames from %s",
             (int)rawFrames.size(), sourceName.c_str());
    if (unresolved > 0) {
        LOG_WARN("SpriteAnimManager: %d frame names in %s have no sprite (id -1)",
                 unresolved, sourceName.c_str());
    }

    const bool hasMeta = j.contains("meta") && j.at("meta").is_object();

    // -- Parse slices (optional) --

    std::vector<RawSlice> rawSlices;

    if (hasMeta && j.at("meta").contains("slices")) {
        for (const auto& sliceJson : j.at("meta").at("slices")) {
            RawSlice rs;
            rs.name = sliceJson.value("name", "slice");

            if (sliceJson.contains("keys")) {
                for (const auto& keyJson : sliceJson.at("keys")) {
                    RawSliceKey rsk;
                    rsk.frame = keyJson.value("frame", 0);

                    if (keyJson.contains("bounds")) {
                        const auto& b = keyJson.at("bounds");
                        rsk.x = b.value("x", 0);
                        rsk.y = b.value("y", 0);
                        rsk.w = b.value("w", 0);
                        rsk.h = b.value("h", 0);
                    } else {
                        rsk.x = rsk.y = rsk.w = rsk.h = 0;
                    }

                    if (keyJson.contains("pivot")) {
                        rsk.pivot.x = keyJson.at("pivot").value("x", 0.0f);
                        rsk.pivot.y = keyJson.at("pivot").value("y", 0.0f);
                        rsk.hasPivot = true;
                    } else {
                        rsk.pivot = Vec2(0.0f, 0.0f);
                        rsk.hasPivot = false;
                    }

                    rs.keys.push_back(rsk);
                }
            }

            rawSlices.push_back(rs);
        }
    }

    // -- Parse frameTags and build SpriteAnimData objects --

    int animCount = 0;

    // Aseprite writes "frameTags": [] for a sheet without tags; other tools
    // leave the member out. Both mean the same.
    const bool hasTags = hasMeta && j.at("meta").contains("frameTags")
                      && !(j.at("meta").at("frameTags").is_array() && j.at("meta").at("frameTags").empty());

    if (!hasTags) {
        // No tags -- create a single animation named "default" from all frames.
        LOG_INFO("SpriteAnimManager: no frameTags in %s, creating 'default' anim",
                 sourceName.c_str());

        auto data = std::make_shared<SpriteAnimData>();
        data->name      = "default";
        data->direction  = AnimDirection::Forward;
        data->looping    = true;

        for (int i = 0; i < (int)rawFrames.size(); i++) {
            SpriteAnimFrame af;
            af.spriteId = rawFrames[(size_t)i].spriteId;
            af.duration = rawFrames[(size_t)i].duration;
            data->frames.push_back(af);
        }

        AppendSlices(rawSlices, 0, (int)rawFrames.size() - 1, *data);

        data->UpdateTotalDuration();
        out.push_back(data);
        animCount = 1;

    } else {
        for (const auto& tag : j.at("meta").at("frameTags")) {
            auto data = std::make_shared<SpriteAnimData>();
            data->name      = tag.value("name", "unnamed");
            const std::string directionText = tag.value("direction", "forward");
            data->direction  = ParseDirection(directionText);
            data->looping    = true;

            // Aseprite 1.3+ exports an optional per-tag "repeat" field.
            // The UI options are Infinite (default; not exported, or
            // exported as the string "0") or a finite count (exported as
            // a string like "1", "3", etc.). Some exporters write a JSON
            // number instead of a string -- accept both.
            //
            // A count plays that many one-way runs and stops; the instance
            // keeps the tally (SpriteAnimData::repeatCount).
            const int repeat = ParseRepeat(tag);
            if (repeat != kRepeatForEver) {
                data->looping = false;
                data->repeatCount = repeat;
            }

            int from = tag.value("from", 0);
            int to   = tag.value("to", 0);

            if (from < 0) from = 0;
            if (to   < 0) to   = 0;
            if (from >= (int)rawFrames.size()) from = (int)rawFrames.size() - 1;
            if (to   >= (int)rawFrames.size()) to   = (int)rawFrames.size() - 1;

            // Some Aseprite exports (and common hand-authoring) express a
            // reverse range as `from > to` directly in the JSON, even
            // though the convention is `from <= to` with a separate
            // direction field. If we see from > to, swap and force the
            // direction to Reverse -- matches the obvious authorial
            // intent ("play frames N..M backward") and avoids dropping
            // the tag entirely.
            if (from > to) {
                std::swap(from, to);
                data->direction = AnimDirection::Reverse;
            }

            for (int i = from; i <= to; i++) {
                SpriteAnimFrame af;
                af.spriteId = rawFrames[(size_t)i].spriteId;
                af.duration = rawFrames[(size_t)i].duration;
                data->frames.push_back(af);
            }

            AppendSlices(rawSlices, from, to, *data);

            data->UpdateTotalDuration();
            out.push_back(data);
            animCount++;

            const std::string repeatText = data->looping ? std::string("forever")
                : (data->repeatCount > 0 ? std::to_string(data->repeatCount) : std::string("once"));
            LOG_INFO("SpriteAnimManager: loaded anim '%s' [%d-%d] %d frames dir=%s repeat=%s",
                     data->name.c_str(), from, to,
                     (int)data->frames.size(),
                     directionText.c_str(),
                     repeatText.c_str());
        }
    }

    return animCount;
}

} // namespace

// =============================================================================
// Library population
// =============================================================================

int SpriteAnimManager::LoadFromAsepriteJson(const std::filesystem::path& jsonPath,
                                            const SpriteIdLookup& lookup)
{
    const std::string shown = PathText(jsonPath);
    std::ifstream file(jsonPath, std::ios::binary);
    if (!file.is_open()) {
        LOG_ERROR("SpriteAnimManager: cannot open JSON: %s", shown.c_str());
        return 0;
    }

    std::ostringstream text;
    text << file.rdbuf();
    return LoadFromAsepriteJsonString(text.str(), lookup, shown);
}

int SpriteAnimManager::LoadFromAsepriteJsonString(const std::string& jsonText,
                                                  const SpriteIdLookup& lookup,
                                                  const std::string& sourceName)
{
    // Everything is built aside first, so a document that fails half way
    // leaves the library untouched.
    std::vector<std::shared_ptr<SpriteAnimData>> built;
    int animCount = 0;

    try {
        const json j = json::parse(jsonText);
        animCount = BuildAnimations(j, lookup, sourceName, built);
    } catch (const std::exception& e) {
        LOG_ERROR("SpriteAnimManager: JSON error in %s: %s",
                  sourceName.c_str(), e.what());
        return 0;
    }

    if (animCount == 0)
        return 0;

    for (auto& data : built)
        m_library[data->name] = data;

    LOG_INFO("SpriteAnimManager: %d animations loaded from %s",
             animCount, sourceName.c_str());
    RebuildAnimNamesCache(m_library, m_animNames);
    return animCount;
}

void SpriteAnimManager::AddAnimationData(std::shared_ptr<SpriteAnimData> data)
{
    if (data && !data->name.empty()) {
        data->UpdateTotalDuration();
        m_library[data->name] = data;
        RebuildAnimNamesCache(m_library, m_animNames);
    }
}

void SpriteAnimManager::RemoveAnimationData(const std::string& name)
{
    m_library.erase(name);
    RebuildAnimNamesCache(m_library, m_animNames);
    if (m_activeName == name) {
        m_instance.Unbind();
        m_activeName.clear();
    }
}

void SpriteAnimManager::ClearLibrary()
{
    m_library.clear();
    m_animNames.clear();
    m_instance.Unbind();
    m_activeName.clear();
    m_followupName.clear();
}

bool SpriteAnimManager::HasAnimation(const std::string& name) const
{
    return m_library.find(name) != m_library.end();
}

const std::vector<std::string>& SpriteAnimManager::GetAnimationNames() const
{
    return m_animNames;
}

std::shared_ptr<const SpriteAnimData> SpriteAnimManager::GetAnimationData(
    const std::string& name) const
{
    auto it = m_library.find(name);
    if (it != m_library.end())
        return it->second;
    return nullptr;
}

// =============================================================================
// Playback
// =============================================================================

bool SpriteAnimManager::Play(const std::string& name, bool restart, float startTime)
{
    m_followupName.clear();

    if (!restart && m_activeName == name && m_instance.IsPlaying())
        return true;

    auto it = m_library.find(name);
    if (it == m_library.end()) {
        LOG_ERROR("SpriteAnimManager::Play: animation '%s' not found", name.c_str());
        return false;
    }

    m_activeName = name;
    m_instance.Bind(it->second);

    // Clear loop override so default JSON behavior is restored
    m_instance.ClearLoopOverride();
    if (restart) {
        m_instance.Reset(startTime); // Pass leftover time
    }
    return true;
}

bool SpriteAnimManager::PlayWithFollowup(const std::string& name,
                                         const std::string& followup)
{
    // Without this check a wrong name would turn the animation that is
    // playing now into a play-once one and chain it to the followup.
    if (!Play(name, true))
        return false;
    m_followupName = followup;
    m_instance.SetLoopOverride(false);
    return true;
}

void SpriteAnimManager::Update(float dt, SpriteAnimInstance::EventCallback cb)
{
    m_instance.Update(dt, cb);

    if (m_instance.IsFinished() && !m_followupName.empty()) {
        std::string next = m_followupName;
        m_followupName.clear();

        // Carry leftover frame time to the next animation
        float leftover = m_instance.GetTimer();
        Play(next, true, leftover);
    }
}

} // namespace sprite_anim
