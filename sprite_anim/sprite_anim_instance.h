// SPDX-License-Identifier: MIT
#pragma once

// -----------------------------------------------------------------------------
// sprite_anim_instance.h
//
// Lightweight playback state for one animation. Holds a shared_ptr to an
// immutable SpriteAnimData and tracks current frame, timer, and direction.
//
// Multiple instances can share the same SpriteAnimData without copying.
// This is the object you put on each game entity.
//
// This file has NO backend dependencies. It is pure playback logic.
//
// Supports:
//   - Forward, Reverse, and PingPong playback (from Aseprite tags)
//   - Per-frame event callbacks (sound triggers, gameplay hooks)
//   - Completion callback (fires once when a non-looping animation ends)
//   - Slice queries forwarded to the bound animation data
//   - Flip X/Y for facing direction changes without separate assets
//
// Rules of playback:
//   - Time is in seconds. Update(dt) adds dt * timeScale to the frame timer
//     and steps over as many frames as that covers, so one large dt can cross
//     several frames.
//   - Frame order. Forward: 0, 1, .. N-1. Reverse: N-1, .. 1, 0.
//     PingPong: 0, 1, .. N-1, N-2, .. 1, 0 and, when looping, on to 1 again
//     (the end frames are not doubled).
//   - A finished non-looping animation rests on the last frame it showed:
//     frame N-1 for Forward, frame 0 for Reverse and for PingPong (frame N-1
//     for a PingPong with an odd repeat count).
//   - A non-looping animation plays SpriteAnimData::repeatCount one-way runs
//     through its frames, then finishes; 0 means once, which for PingPong is
//     there and back. This is how Aseprite counts a tag's repeat. A loop
//     override of false means once, whatever the count.
//   - The event callback fires once for each frame ENTERED that has an event
//     tag, in order, also when one Update steps over several frames. The frame
//     an animation starts on is not "entered", so its tag fires only when a
//     loop comes back to it; SetFireStartEvent(true) makes the first Update
//     after a start fire it as well.
//   - After a stall. When one Update of a looping animation covers kMaxLoops
//     whole passes or more, the whole passes are skipped: the animation lands
//     on the frame it would have reached, and only the events of what is left
//     (less than one pass) fire. Shorter steps replay every loop and event.
//   - A callback may call anything on this instance, including Bind.
//   - A negative time scale does not play backward; the timer just runs down
//     and nothing advances until it is positive again.
// -----------------------------------------------------------------------------

#include <cmath>
#include <functional>
#include <memory>
#include "sprite_anim_defs.h"

namespace sprite_anim {

// -----------------------------------------------------------------------------
// SpriteAnimDrawState
// What a renderer needs to draw the current frame. Filled by
// SpriteAnimInstance::GetDrawState. Position, colour, scale and rotation are
// the program's own and are not kept here.
// -----------------------------------------------------------------------------
struct SpriteAnimDrawState {
    int  spriteId    = -1;
    int  frameIndex  = 0;
    bool flipX       = false;
    bool flipY       = false;
    Vec2 pivotOffset = Vec2(0.0f, 0.0f);
};

class SpriteAnimInstance {
public:
    using EventCallback      = std::function<void(const std::string& eventName)>;
    using CompletionCallback = std::function<void(const std::string& animName)>;

    // -----------------------------------------------------------------
    // Binding
    // -----------------------------------------------------------------

    // Binding new data resets playback and starts playing. Binding the data
    // that is already bound does nothing.
    void Bind(std::shared_ptr<const SpriteAnimData> data) {
        if (m_data == data)
            return;
        m_data = data;
        Reset();
    }

    void Unbind() {
        m_data = nullptr;
        m_currentFrame = 0;
        m_timer = 0.0f;
        m_playing = false;
        m_finished = false;
        m_pingForward = true;
        m_passesDone = 0;
        m_startPending = false;
    }

    std::shared_ptr<const SpriteAnimData> GetData() const { return m_data; }

    // -----------------------------------------------------------------
    // Playback control
    // -----------------------------------------------------------------

    void Play()  { m_playing = true;  m_finished = false; }
    void Pause() { m_playing = false; }
    // Editor scrubbing: clamp to a real frame, reset elapsed time, and pause.
    void SeekFrame(int index) {
        if (!m_data || m_data->frames.empty()) return;
        if (index < 0) index = 0;
        if (index >= static_cast<int>(m_data->frames.size())) index = static_cast<int>(m_data->frames.size()) - 1;
        m_currentFrame = index;
        m_timer = 0.0f;
        m_playing = false;
        m_finished = false;
        m_pingForward = true;
        m_passesDone = 0;
        m_startPending = false;
    }
    void Stop() {
        m_playing = false; m_finished = false; m_currentFrame = 0; m_timer = 0.0f;
        m_pingForward = true; m_passesDone = 0; m_startPending = false;
    }

    void Reset(float startTime = 0.0f) {
        // For Reverse anims the natural starting frame is the LAST one in
        // the tag's range (so playback runs N -> N-1 -> ... -> 0 cleanly).
        // Starting at 0 would show one frame of the wrong end before
        // decrementing and wrapping to frameCount-1.
        if (m_data && !m_data->frames.empty()
         && m_data->direction == AnimDirection::Reverse) {
            m_currentFrame = (int)m_data->frames.size() - 1;
        } else {
            m_currentFrame = 0;
        }
        m_timer = startTime;
        m_finished = false;
        m_playing = true;
        m_pingForward = true;
        m_passesDone = 0;
        m_startPending = true;
    }

    void SetTimeScale(float scale) { m_timeScale = scale; }
    float GetTimeScale() const { return m_timeScale; }
    float GetTimer() const { return m_timer; }

    void SetLoopOverride(bool loop) { m_loopOverride = loop; m_hasLoopOverride = true; }
    void ClearLoopOverride()        { m_hasLoopOverride = false; }

    void SetFlipX(bool flip) { m_flipX = flip; }
    void SetFlipY(bool flip) { m_flipY = flip; }
    bool GetFlipX() const    { return m_flipX; }
    bool GetFlipY() const    { return m_flipY; }

    void SetCompletionCallback(CompletionCallback cb) { m_completionCb = cb; }

    // Off by default. When on, the first Update after a start (Bind of new
    // data, Reset, or the manager's Play with restart) fires the event tag of
    // the frame the animation starts on, before any time is added.
    void SetFireStartEvent(bool fire) { m_fireStartEvent = fire; }
    bool GetFireStartEvent() const    { return m_fireStartEvent; }

    // One Update of a looping animation that covers this many whole passes or
    // more skips them (see "After a stall" at the top of this file).
    static constexpr int kMaxLoops = 4;

    // -----------------------------------------------------------------
    // Update
    // -----------------------------------------------------------------

    void Update(float deltaTime, EventCallback eventCb = nullptr) {
        if (!m_playing || m_finished || !m_data || m_data->frames.empty())
            return;

        // A NaN or infinite step would never be used up by the loop below.
        const float step = deltaTime * m_timeScale;
        if (!std::isfinite(step))
            return;

        // Own the data for the length of this call: a callback may bind other
        // data, and the loop must not go on reading frames that are no longer
        // the bound ones.
        const std::shared_ptr<const SpriteAnimData> data = m_data;
        const auto& frames = data->frames;
        const int frameCount = (int)frames.size();
        const bool shouldLoop = m_hasLoopOverride ? m_loopOverride : data->looping;
        // One-way runs a non-looping animation plays, as Aseprite counts a
        // tag's repeat. "Once" is one run, or two (there and back) for
        // PingPong; an override of false means once.
        const int once = (data->direction == AnimDirection::PingPong) ? 2 : 1;
        const int passes = (m_hasLoopOverride || data->repeatCount < 1) ? once : data->repeatCount;

        if (m_startPending) {
            m_startPending = false;
            if (m_fireStartEvent && eventCb && !frames[Index(m_currentFrame)].eventTag.empty()) {
                eventCb(frames[Index(m_currentFrame)].eventTag);
                // The callback bound other data, or stopped playback.
                if (m_data != data || !m_playing || m_finished)
                    return;
            }
        }

        m_timer += step;

        // After a stall: whole passes of a looping animation bring it back to
        // the frame and direction it is on now, so they can be dropped.
        if (shouldLoop) {
            const float pass = PassDuration(*data);
            if (pass > 0.0f && m_timer >= pass * (float)kMaxLoops)
                m_timer = std::fmod(m_timer, pass);
        }

        // True when the animation goes round again at an end: always when
        // looping, otherwise until the passes are used up.
        auto again = [&]() {
            if (shouldLoop)
                return true;
            if (m_passesDone + 1 < passes) {
                m_passesDone++;
                return true;
            }
            return false;
        };

        // Frames without a duration use up no time. Count the steps over them
        // so an animation made only of such frames cannot loop forever.
        int zeroSteps = 0;

        for (;;) {
            const float raw = frames[Index(m_currentFrame)].duration;
            const float duration = (raw > 0.0f) ? raw : 0.0f;
            if (m_timer < duration)
                break;

            if (duration > 0.0f) {
                zeroSteps = 0;
            } else if (++zeroSteps > frameCount * 2) {
                m_timer = 0.0f;
                break;
            }

            m_timer -= duration;

            bool atEnd = false;

            switch (data->direction) {
            case AnimDirection::Forward:
                m_currentFrame++;
                if (m_currentFrame >= frameCount) {
                    if (again()) {
                        m_currentFrame = 0;
                    } else {
                        m_currentFrame = frameCount - 1;
                        atEnd = true;
                    }
                }
                break;

            case AnimDirection::Reverse:
                if (m_currentFrame == 0) {
                    if (again()) {
                        m_currentFrame = frameCount - 1;
                    } else {
                        atEnd = true;
                    }
                } else {
                    m_currentFrame--;
                }
                break;

            case AnimDirection::PingPong:
                if (m_pingForward) {
                    m_currentFrame++;
                    if (m_currentFrame >= frameCount) {
                        if (again()) {
                            // Turn at the top: the last frame is not shown twice.
                            m_pingForward = false;
                            m_currentFrame = (frameCount >= 2) ? frameCount - 2 : 0;
                        } else {
                            // An odd count ends on the way out.
                            m_currentFrame = frameCount - 1;
                            atEnd = true;
                        }
                    }
                } else {
                    if (m_currentFrame == 0) {
                        if (again()) {
                            // Turn at the bottom: frame 0 is not shown twice.
                            m_pingForward = true;
                            m_currentFrame = (frameCount >= 2) ? 1 : 0;
                        } else {
                            atEnd = true;
                        }
                    } else {
                        m_currentFrame--;
                    }
                }
                break;
            }

            if (atEnd) {
                m_playing = false;
                m_finished = true;
                if (m_completionCb) {
                    // Call a copy: the callback may replace itself.
                    const CompletionCallback cb = m_completionCb;
                    cb(data->name);
                }
                break;
            }

            if (eventCb && !frames[Index(m_currentFrame)].eventTag.empty()) {
                eventCb(frames[Index(m_currentFrame)].eventTag);
                // The callback bound other data, or stopped playback.
                if (m_data != data || !m_playing || m_finished)
                    break;
            }
        }
    }

    // -----------------------------------------------------------------
    // Query
    // -----------------------------------------------------------------

    int GetCurrentSpriteId() const {
        if (!m_data || m_data->frames.empty())
            return -1;
        return m_data->frames[Index(m_currentFrame)].spriteId;
    }

    int GetCurrentFrameIndex() const {
        return m_currentFrame;
    }

    Vec2 GetCurrentPivotOffset() const {
        if (!m_data || m_data->frames.empty())
            return Vec2(0.0f, 0.0f);
        return m_data->frames[Index(m_currentFrame)].pivotOffset;
    }

    float GetCurrentFrameDuration() const {
        if (!m_data || m_data->frames.empty())
            return 0.0f;
        return m_data->frames[Index(m_currentFrame)].duration;
    }

    // Everything a renderer needs for the current frame. Returns false, and
    // leaves `out` at its defaults, when there is nothing to draw (no data
    // bound, or the current frame has no sprite).
    bool GetDrawState(SpriteAnimDrawState& out) const {
        out = SpriteAnimDrawState();
        const int id = GetCurrentSpriteId();
        if (id < 0)
            return false;
        out.spriteId    = id;
        out.frameIndex  = m_currentFrame;
        out.flipX       = m_flipX;
        out.flipY       = m_flipY;
        out.pivotOffset = GetCurrentPivotOffset();
        return true;
    }

    // How far through one pass the animation is, 0..1, rising in play order
    // for every direction. One pass is the frames once (Forward, Reverse) or
    // there and back, 0 .. N-1 .. 0 (PingPong). A finished animation reports 1.
    // With a repeat count it starts again from 0 on each pass; a PingPong that
    // ends on the way out (an odd count) goes from about a half straight to 1.
    float GetProgress() const {
        if (!m_data || m_data->frames.empty())
            return 0.0f;
        if (m_finished)
            return 1.0f;

        const auto& frames = m_data->frames;
        const int frameCount = (int)frames.size();

        float total = 0.0f;
        for (const auto& f : frames)
            total += f.duration;

        float elapsed = 0.0f;
        switch (m_data->direction) {
        case AnimDirection::Forward:
            for (int i = 0; i < m_currentFrame; i++)
                elapsed += frames[Index(i)].duration;
            break;

        case AnimDirection::Reverse:
            for (int i = m_currentFrame + 1; i < frameCount; i++)
                elapsed += frames[Index(i)].duration;
            break;

        case AnimDirection::PingPong:
            if (m_pingForward || frameCount < 2) {
                for (int i = 0; i < m_currentFrame; i++)
                    elapsed += frames[Index(i)].duration;
            } else {
                // The whole way up, then the frames already shown coming down.
                elapsed = total;
                for (int i = m_currentFrame + 1; i <= frameCount - 2; i++)
                    elapsed += frames[Index(i)].duration;
            }
            if (frameCount >= 2)
                total = total * 2.0f - frames[Index(frameCount - 1)].duration;
            break;
        }

        if (!(total > 0.0f))
            return 0.0f;

        const float progress = (elapsed + m_timer) / total;
        if (!(progress > 0.0f)) return 0.0f;
        if (progress > 1.0f)    return 1.0f;
        return progress;
    }

    bool IsPlaying()  const { return m_playing; }
    bool IsFinished() const { return m_finished; }
    bool IsBound()    const { return m_data != nullptr; }

    const AnimSlice* FindSlice(const std::string& name) const {
        if (!m_data) return nullptr;
        return m_data->FindSlice(name, m_currentFrame);
    }

    const std::string& GetAnimName() const {
        static const std::string empty;
        return m_data ? m_data->name : empty;
    }

private:
    static size_t Index(int frame) { return static_cast<size_t>(frame); }

    // Time one whole pass of a looping animation takes: every frame once, or
    // for PingPong every frame twice except the two end frames. Frames with a
    // duration of zero or less count as zero, as in Update.
    static float PassDuration(const SpriteAnimData& data) {
        const auto& frames = data.frames;
        const size_t count = frames.size();
        float total = 0.0f;
        for (const auto& f : frames)
            total += (f.duration > 0.0f) ? f.duration : 0.0f;
        if (data.direction == AnimDirection::PingPong && count >= 2) {
            const float first = frames[0].duration > 0.0f ? frames[0].duration : 0.0f;
            const float last  = frames[count - 1].duration > 0.0f ? frames[count - 1].duration : 0.0f;
            total = total * 2.0f - first - last;
        }
        return total;
    }

    std::shared_ptr<const SpriteAnimData> m_data;
    int    m_currentFrame  = 0;
    float  m_timer         = 0.0f;
    float  m_timeScale     = 1.0f;
    bool   m_playing       = false;
    bool   m_finished      = false;
    bool   m_pingForward   = true;
    bool   m_flipX         = false;
    bool   m_flipY         = false;
    bool   m_hasLoopOverride = false;
    bool   m_loopOverride    = true;
    bool   m_fireStartEvent  = false;
    bool   m_startPending    = false;
    int    m_passesDone      = 0;

    CompletionCallback m_completionCb;
};

} // namespace sprite_anim
