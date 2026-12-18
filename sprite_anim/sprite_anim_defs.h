// SPDX-License-Identifier: MIT
#pragma once

// -----------------------------------------------------------------------------
// sprite_anim_defs.h
//
// Animation data definitions for the sprite animation system.
// Supports Aseprite JSON export format natively:
//   - Per-frame duration (milliseconds in Aseprite, stored as seconds here)
//   - Frame tags with direction (forward, reverse, pingpong)
//   - Per-frame event tags for triggering sounds/logic
//   - Slice data for hitboxes and attachment points
//
// Data is separated from playback state. SpriteAnimData is immutable once
// built and can be shared (via shared_ptr) across many SpriteAnimInstance
// objects without copying.
//
// This file has NO backend dependencies. It is pure data. It needs only
// MathUtils.h from the math module (for the 2D vector type).
//
// Everything is in namespace sprite_anim.
// -----------------------------------------------------------------------------

#include <string>
#include <vector>
#include "MathUtils.h"

namespace sprite_anim {

using Vec2 = aae::math::vec2;

// -----------------------------------------------------------------------------
// AnimDirection
// Matches Aseprite's "direction" field on frameTags.
// -----------------------------------------------------------------------------
enum class AnimDirection {
    Forward,
    Reverse,
    PingPong
};

// -----------------------------------------------------------------------------
// SpriteAnimFrame
// One frame of animation. spriteId is whatever number the program's sprite
// renderer uses for a sprite (an atlas index, for example); the animation code
// only stores it and hands it back. -1 means "no sprite". Duration is in
// seconds.
// -----------------------------------------------------------------------------
struct SpriteAnimFrame {
    int         spriteId    = -1;
    float       duration    = 0.1f;
    std::string eventTag;
    Vec2        pivotOffset = Vec2(0.0f, 0.0f);
};

// -----------------------------------------------------------------------------
// AnimSlice
// One key of a named rectangle, parsed from Aseprite's "slices" block.
// Useful for hitboxes, hurtboxes, and attachment points.
// A key holds from its frame until the next key of the same name, as in
// Aseprite: a slice keyed on frame 0 only is there on every frame.
// The frame index here is relative to the animation (0 = first frame of tag),
// not the global sheet frame index.
// -----------------------------------------------------------------------------
struct AnimSlice {
    std::string name;
    int         frameIndex = 0;
    int         x = 0;
    int         y = 0;
    int         w = 0;
    int         h = 0;
    Vec2        pivot = Vec2(0.0f, 0.0f);
    bool        hasPivot = false;
};

// -----------------------------------------------------------------------------
// SpriteAnimData
// Immutable definition of a single named animation (one Aseprite tag).
// Shared across instances via shared_ptr<const SpriteAnimData>.
// -----------------------------------------------------------------------------

struct SpriteAnimData {
    std::string                  name;
    std::vector<SpriteAnimFrame> frames;
    AnimDirection                direction = AnimDirection::Forward;
    bool                         looping = true;
    // Used only when looping is false: how much plays before the animation
    // finishes. It is Aseprite's "repeat" and counts one-way runs through the
    // frames: for PingPong 1 is 0 .. N-1 and stop, 2 is there and back, 3 is
    // there, back and there again. 0 (the default) is "once": the frames
    // once, and for PingPong there and back.
    int                          repeatCount = 0;
    std::vector<AnimSlice>       slices;

    // Cached to prevent per-frame loop in GetProgress()
    float totalDuration = 0.0f;

    float GetTotalDuration() const {
        return totalDuration;
    }

    int GetFrameCount() const {
        return (int)frames.size();
    }

    // The key of `sliceName` in effect on `animFrame`: the one with the
    // latest frame at or before it. Null before the slice's first key, and
    // for a name the animation does not have.
    const AnimSlice* FindSlice(const std::string& sliceName, int animFrame) const {
        const AnimSlice* best = nullptr;
        for (const auto& s : slices) {
            if (s.name == sliceName && s.frameIndex <= animFrame
             && (!best || s.frameIndex >= best->frameIndex))
                best = &s;
        }
        return best;
    }

    // Call this after populating frames. SpriteAnimManager::AddAnimationData
    // and the JSON loader call it for you; data bound straight to a
    // SpriteAnimInstance needs the call from the program.
    void UpdateTotalDuration() {
        totalDuration = 0.0f;
        for (const auto& f : frames)
            totalDuration += f.duration;
    }
};

} // namespace sprite_anim
