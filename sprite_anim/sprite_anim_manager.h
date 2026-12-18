// SPDX-License-Identifier: MIT
#pragma once

// -----------------------------------------------------------------------------
// sprite_anim_manager.h
//
// Manages a library of named animations and drives playback for one entity.
// Each game entity that animates owns one SpriteAnimManager.
//
// IMPORTANT: This class has NO renderer dependency. It never draws and never
// sees a texture. It meets the program's sprite renderer in two places only:
//   - SpriteIdLookup    (frame name -> sprite id, used during JSON load)
//   - GetDrawState()    (sprite id, flips and pivot of the current frame,
//                        which the program passes to its own draw call)
//
// The animation library (m_library) can be populated two ways:
//   1. LoadFromAsepriteJson() / LoadFromAsepriteJsonString() - parse an
//      Aseprite spritesheet JSON export and create one SpriteAnimData per
//      frameTag.
//   2. AddAnimationData()     - manually add a pre-built SpriteAnimData.
//
// Typical Aseprite workflow (MySheet stands for the program's sprite sheet):
//   MySheet sheet;
//   sheet.Load("data/player.json");
//
//   sprite_anim::SpriteAnimManager anim;
//   anim.LoadFromAsepriteJson("data/player.json",
//       [&](const std::string& frameName) { return sheet.IdByName(frameName); });
//   anim.Play("idle");
//
//   Per frame:
//     anim.Update(dt);
//     sprite_anim::SpriteAnimDrawState s;
//     if (anim.GetDrawState(s))
//         sheet.Draw(x, y, s.spriteId, s.flipX, s.flipY);
//
// Logging goes through sys_log (LOG_INFO, LOG_WARN, LOG_ERROR). Define
// SPRITE_ANIM_NO_LOG for sprite_anim_manager.cpp to build without it.
// -----------------------------------------------------------------------------

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "sprite_anim_instance.h"

namespace sprite_anim {

class SpriteAnimManager {
public:
    // Turns a frame name into the program's sprite id. The name is the
    // frame's "filename" from the JSON with any folder and the extension
    // removed ("sprites/hero 3.aseprite" -> "hero 3"). Return -1 for a name
    // the sheet does not have.
    using SpriteIdLookup = std::function<int(const std::string& frameName)>;

    // -----------------------------------------------------------------
    // Library population
    // -----------------------------------------------------------------

    // Parse an Aseprite JSON spritesheet export and build one SpriteAnimData
    // per frameTag found in meta.frameTags. With no tags (no meta.frameTags,
    // or an empty list, which is what Aseprite writes for a sheet without
    // tags), one looping animation named "default" is made from every frame.
    //
    // A tag's "repeat" count becomes SpriteAnimData::repeatCount: the tag
    // plays that many one-way runs and finishes, as in Aseprite. No "repeat",
    // or 0, loops for ever.
    //
    // Sprite ids come from `lookup`, called once per frame of the sheet. With
    // an empty lookup the sprite id is the frame's position in the sheet
    // (0 for the first frame).
    //
    // jsonPath is a std::filesystem::path, so any file name works on Windows
    // when the path is built from wide or UTF-8 (char8_t) text. A plain
    // std::string converts too, read in the system code page as before.
    // Animations already in the library stay, except those a loaded tag
    // replaces by name.
    //
    // Returns the number of animations loaded, or 0 on failure. A failure
    // (missing file, text that is not JSON, JSON of the wrong shape, no
    // frames) is logged and leaves the library as it was.
    int LoadFromAsepriteJson(const std::filesystem::path& jsonPath,
                             const SpriteIdLookup& lookup = nullptr);

    // The same from JSON text in memory. sourceName is used in log lines only.
    int LoadFromAsepriteJsonString(const std::string& jsonText,
                                   const SpriteIdLookup& lookup = nullptr,
                                   const std::string& sourceName = "<memory>");

    // Manually add a pre-built animation to the library. Its total duration
    // is computed here. Data with an empty name is ignored.
    void AddAnimationData(std::shared_ptr<SpriteAnimData> data);

    // Remove an animation from the library by name. If it is the one
    // playing, playback stops and nothing is bound.
    void RemoveAnimationData(const std::string& name);

    // Clear the entire library.
    void ClearLibrary();

    // Check if an animation exists in the library.
    bool HasAnimation(const std::string& name) const;

    // Get all animation names in the library, sorted.
    const std::vector<std::string>& GetAnimationNames() const;

    // Get raw animation data by name (for inspection or sharing).
    std::shared_ptr<const SpriteAnimData> GetAnimationData(const std::string& name) const;

    // -----------------------------------------------------------------
    // Playback
    // -----------------------------------------------------------------

    // Play a named animation. If restart is true (default), resets to
    // the first frame even if already playing that animation. Clears any
    // followup and any loop override. Returns false, logs, and leaves the
    // current animation playing when the name is not in the library.
    bool Play(const std::string& name, bool restart = true, float startTime = 0.0f);

    // Play a named animation once, and when it finishes, automatically
    // transition to another animation (useful for attack -> idle chains).
    // The time left over when the first one ends is carried into the second.
    // Returns false and changes nothing when `name` is not in the library.
    bool PlayWithFollowup(const std::string& name, const std::string& followup);

    // Update the current animation by deltaTime seconds.
    void Update(float dt, SpriteAnimInstance::EventCallback cb = nullptr);

    // -----------------------------------------------------------------
    // Drawing
    // -----------------------------------------------------------------

    // Fill `out` with what the program's renderer needs to draw the current
    // frame: sprite id, frame index, flips, pivot offset. Returns false when
    // there is nothing to draw (nothing playing, or a frame with no sprite).
    bool GetDrawState(SpriteAnimDrawState& out) const {
        return m_instance.GetDrawState(out);
    }

    // -----------------------------------------------------------------
    // State queries
    // -----------------------------------------------------------------

    const std::string& GetActiveName() const { return m_activeName; }
    bool IsPlaying()  const { return m_instance.IsPlaying(); }
    bool IsFinished() const { return m_instance.IsFinished(); }
    int  GetCurrentSpriteId() const { return m_instance.GetCurrentSpriteId(); }
    int  GetCurrentFrameIndex() const { return m_instance.GetCurrentFrameIndex(); }
    float GetProgress() const { return m_instance.GetProgress(); }

    SpriteAnimInstance&       GetInstance()       { return m_instance; }
    const SpriteAnimInstance& GetInstance() const { return m_instance; }

    const AnimSlice* FindSlice(const std::string& sliceName) const {
        return m_instance.FindSlice(sliceName);
    }

private:
    std::unordered_map<std::string, std::shared_ptr<SpriteAnimData>> m_library;
    std::vector<std::string> m_animNames;

    SpriteAnimInstance m_instance;
    std::string        m_activeName;
    std::string        m_followupName;
};

} // namespace sprite_anim
