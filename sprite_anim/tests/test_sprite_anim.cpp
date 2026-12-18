// SPDX-License-Identifier: MIT
// test_sprite_anim.cpp: tests of sprite_anim (data, instance playback, manager,
// Aseprite JSON loading). No data files: every JSON document is a string here.
//
// Usage: test_sprite_anim [scratch_folder]
//   scratch_folder is where the one file-path load test and the log file go
//   (default: the current folder).
//
// Built twice by the scripts:
//   - with SPRITE_ANIM_TEST_SYS_LOG and the real sys_log.cpp: also checks that
//     the manager's log lines reach the log file;
//   - with sprite_anim_manager.cpp compiled under SPRITE_ANIM_NO_LOG and no
//     sys_log at all.

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "sprite_anim_manager.h"
#include "microtest.h"

#if defined(SPRITE_ANIM_TEST_SYS_LOG)
#include "sys_log.h"
#endif

namespace {

using namespace sprite_anim;

using Strings = std::vector<std::string>;

// Frame i gets sprite id 100 + i. Durations are binary fractions so the frame
// boundaries are exact.
std::shared_ptr<SpriteAnimData> MakeAnim(const std::string& name,
                                         const std::vector<float>& durations,
                                         AnimDirection direction = AnimDirection::Forward,
                                         bool looping = true,
                                         const Strings& events = Strings())
{
    auto data = std::make_shared<SpriteAnimData>();
    data->name = name;
    data->direction = direction;
    data->looping = looping;
    for (size_t i = 0; i < durations.size(); i++) {
        SpriteAnimFrame f;
        f.spriteId = 100 + (int)i;
        f.duration = durations[i];
        if (i < events.size())
            f.eventTag = events[i];
        data->frames.push_back(f);
    }
    data->UpdateTotalDuration();
    return data;
}

// Steps `inst` by `dt` `count` times and returns the frame index after each step.
std::vector<int> StepFrames(SpriteAnimInstance& inst, float dt, int count)
{
    std::vector<int> out;
    for (int i = 0; i < count; i++) {
        inst.Update(dt);
        out.push_back(inst.GetCurrentFrameIndex());
    }
    return out;
}

// ---------------------------------------------------------------------------
// Data
// ---------------------------------------------------------------------------

void TestData()
{
    SpriteAnimData empty;
    CHECK(empty.GetFrameCount() == 0);
    CHECK(empty.GetTotalDuration() == 0.0f);
    CHECK(empty.direction == AnimDirection::Forward);
    CHECK(empty.looping);
    CHECK(empty.FindSlice("x", 0) == nullptr);

    SpriteAnimFrame frame;
    CHECK(frame.spriteId == -1);
    CHECK(near(frame.duration, 0.1f));
    CHECK(frame.eventTag.empty());

    auto data = MakeAnim("a", { 0.25f, 0.5f, 0.125f });
    CHECK(data->GetFrameCount() == 3);
    CHECK(near(data->GetTotalDuration(), 0.875f));
}

// ---------------------------------------------------------------------------
// Durations and frame advance
// ---------------------------------------------------------------------------

void TestDurations()
{
    SpriteAnimInstance inst;
    CHECK(!inst.IsBound());
    CHECK(!inst.IsPlaying());
    CHECK(inst.GetCurrentSpriteId() == -1);
    CHECK(inst.GetCurrentFrameDuration() == 0.0f);
    CHECK(inst.GetAnimName().empty());
    inst.Update(1.0f);                       // unbound: nothing happens
    CHECK(inst.GetCurrentFrameIndex() == 0);

    auto data = MakeAnim("a", { 0.25f, 0.5f, 0.125f });
    inst.Bind(data);
    CHECK(inst.IsBound());
    CHECK(inst.IsPlaying());                 // binding starts playback
    CHECK(!inst.IsFinished());
    CHECK(inst.GetAnimName() == "a");
    CHECK(inst.GetData() == data);
    CHECK(inst.GetCurrentFrameIndex() == 0);
    CHECK(inst.GetCurrentSpriteId() == 100);
    CHECK(near(inst.GetCurrentFrameDuration(), 0.25f));

    inst.Update(0.125f);
    CHECK(inst.GetCurrentFrameIndex() == 0);
    CHECK(near(inst.GetTimer(), 0.125f));
    inst.Update(0.125f);                     // exactly the frame's duration: advance
    CHECK(inst.GetCurrentFrameIndex() == 1);
    CHECK(near(inst.GetTimer(), 0.0f));
    CHECK(inst.GetCurrentSpriteId() == 101);
    CHECK(near(inst.GetCurrentFrameDuration(), 0.5f));
    inst.Update(0.25f);                      // frame 1 is longer
    CHECK(inst.GetCurrentFrameIndex() == 1);
    inst.Update(0.25f);
    CHECK(inst.GetCurrentFrameIndex() == 2);
    inst.Update(0.125f);                     // wraps
    CHECK(inst.GetCurrentFrameIndex() == 0);
    CHECK(inst.IsPlaying());

    // One large dt crosses several frames.
    inst.Reset();
    inst.Update(0.8125f);                    // 0.25 + 0.5 used, 0.0625 into frame 2
    CHECK(inst.GetCurrentFrameIndex() == 2);
    CHECK(near(inst.GetTimer(), 0.0625f));

    // Two whole loops and a bit: 2 * 0.875 + 0.3125 -> frame 1.
    inst.Reset();
    inst.Update(2.0625f);
    CHECK(inst.GetCurrentFrameIndex() == 1);
    CHECK(near(inst.GetTimer(), 0.0625f));

    // Binding the same data again does not restart.
    inst.Bind(data);
    CHECK(inst.GetCurrentFrameIndex() == 1);

    // Reset with a start time.
    inst.Reset(0.25f);
    CHECK(inst.GetCurrentFrameIndex() == 0);
    inst.Update(0.0f);
    CHECK(inst.GetCurrentFrameIndex() == 1);

    inst.Unbind();
    CHECK(!inst.IsBound());
    CHECK(!inst.IsPlaying());
    CHECK(inst.GetCurrentSpriteId() == -1);
}

// ---------------------------------------------------------------------------
// Directions, looping and where a finished animation rests
// ---------------------------------------------------------------------------

void TestForward()
{
    const std::vector<float> d = { 0.25f, 0.25f, 0.25f };

    SpriteAnimInstance loop;
    loop.Bind(MakeAnim("f", d, AnimDirection::Forward, true));
    CHECK(StepFrames(loop, 0.25f, 7) == (std::vector<int>{ 1, 2, 0, 1, 2, 0, 1 }));
    CHECK(loop.IsPlaying());
    CHECK(!loop.IsFinished());

    SpriteAnimInstance once;
    int completions = 0;
    std::string completedName;
    once.SetCompletionCallback([&](const std::string& n) { completions++; completedName = n; });
    once.Bind(MakeAnim("f_once", d, AnimDirection::Forward, false));
    CHECK(StepFrames(once, 0.25f, 2) == (std::vector<int>{ 1, 2 }));
    CHECK(!once.IsFinished());
    CHECK(completions == 0);
    once.Update(0.25f);                      // the last frame's time is up
    CHECK(once.IsFinished());
    CHECK(!once.IsPlaying());
    CHECK(once.GetCurrentFrameIndex() == 2); // rests on the last frame
    CHECK(once.GetCurrentSpriteId() == 102);
    CHECK(completions == 1);
    CHECK(completedName == "f_once");
    once.Update(5.0f);                       // finished: nothing more
    once.Update(5.0f);
    CHECK(completions == 1);
    CHECK(once.GetCurrentFrameIndex() == 2);

    // Finishing inside one large dt.
    SpriteAnimInstance big;
    int bigDone = 0;
    big.SetCompletionCallback([&](const std::string&) { bigDone++; });
    big.Bind(MakeAnim("f_big", d, AnimDirection::Forward, false));
    big.Update(10.0f);
    CHECK(big.IsFinished());
    CHECK(big.GetCurrentFrameIndex() == 2);
    CHECK(bigDone == 1);
    CHECK(near(big.GetTimer(), 9.25f));      // what was left over

    // Play() after the end starts it moving again; Reset() restarts it.
    big.Reset();
    CHECK(big.IsPlaying());
    CHECK(!big.IsFinished());
    CHECK(big.GetCurrentFrameIndex() == 0);
    big.Update(10.0f);
    CHECK(bigDone == 2);
}

void TestReverse()
{
    const std::vector<float> d = { 0.25f, 0.25f, 0.25f };

    SpriteAnimInstance loop;
    loop.Bind(MakeAnim("r", d, AnimDirection::Reverse, true));
    CHECK(loop.GetCurrentFrameIndex() == 2); // starts on the last frame
    CHECK(loop.GetCurrentSpriteId() == 102);
    CHECK(StepFrames(loop, 0.25f, 7) == (std::vector<int>{ 1, 0, 2, 1, 0, 2, 1 }));

    SpriteAnimInstance once;
    int completions = 0;
    once.SetCompletionCallback([&](const std::string&) { completions++; });
    once.Bind(MakeAnim("r_once", d, AnimDirection::Reverse, false));
    CHECK(StepFrames(once, 0.25f, 2) == (std::vector<int>{ 1, 0 }));
    CHECK(!once.IsFinished());
    once.Update(0.25f);
    CHECK(once.IsFinished());
    CHECK(once.GetCurrentFrameIndex() == 0); // rests on frame 0
    CHECK(completions == 1);
    once.Update(1.0f);
    CHECK(completions == 1);

    SpriteAnimInstance big;
    big.Bind(MakeAnim("r_big", d, AnimDirection::Reverse, false));
    big.Update(100.0f);
    CHECK(big.IsFinished());
    CHECK(big.GetCurrentFrameIndex() == 0);
}

void TestPingPong()
{
    const std::vector<float> d3 = { 0.25f, 0.25f, 0.25f };

    SpriteAnimInstance loop;
    loop.Bind(MakeAnim("p", d3, AnimDirection::PingPong, true));
    CHECK(loop.GetCurrentFrameIndex() == 0);
    CHECK(StepFrames(loop, 0.25f, 9) == (std::vector<int>{ 1, 2, 1, 0, 1, 2, 1, 0, 1 }));
    CHECK(loop.IsPlaying());

    SpriteAnimInstance once;
    int completions = 0;
    once.SetCompletionCallback([&](const std::string&) { completions++; });
    once.Bind(MakeAnim("p_once", d3, AnimDirection::PingPong, false));
    CHECK(StepFrames(once, 0.25f, 4) == (std::vector<int>{ 1, 2, 1, 0 }));
    CHECK(!once.IsFinished());               // frame 0 still has its time to show
    once.Update(0.25f);
    CHECK(once.IsFinished());
    CHECK(once.GetCurrentFrameIndex() == 0); // rests on frame 0
    CHECK(completions == 1);

    // Two frames: neither end is shown twice.
    const std::vector<float> d2 = { 0.25f, 0.25f };
    SpriteAnimInstance two;
    two.Bind(MakeAnim("p2", d2, AnimDirection::PingPong, true));
    CHECK(StepFrames(two, 0.25f, 6) == (std::vector<int>{ 1, 0, 1, 0, 1, 0 }));

    SpriteAnimInstance twoOnce;
    twoOnce.Bind(MakeAnim("p2_once", d2, AnimDirection::PingPong, false));
    CHECK(StepFrames(twoOnce, 0.25f, 2) == (std::vector<int>{ 1, 0 }));
    CHECK(!twoOnce.IsFinished());
    twoOnce.Update(0.25f);
    CHECK(twoOnce.IsFinished());
    CHECK(twoOnce.GetCurrentFrameIndex() == 0);

    // One frame: stays on it, and a play-once one still ends.
    SpriteAnimInstance one;
    one.Bind(MakeAnim("p1", { 0.25f }, AnimDirection::PingPong, true));
    CHECK(StepFrames(one, 0.25f, 4) == (std::vector<int>{ 0, 0, 0, 0 }));
    CHECK(one.IsPlaying());
    SpriteAnimInstance oneOnce;
    oneOnce.Bind(MakeAnim("p1_once", { 0.25f }, AnimDirection::PingPong, false));
    oneOnce.Update(10.0f);
    CHECK(oneOnce.IsFinished());
    CHECK(oneOnce.GetCurrentFrameIndex() == 0);

    // One large dt through a whole there-and-back pass: 4 steps -> frame 0.
    SpriteAnimInstance big;
    big.Bind(MakeAnim("p_big", d3, AnimDirection::PingPong, true));
    big.Update(1.0f);
    CHECK(big.GetCurrentFrameIndex() == 0);
    big.Update(0.5f);
    CHECK(big.GetCurrentFrameIndex() == 2);
}

// ---------------------------------------------------------------------------
// Loop override, time scale, pause, seek, stop
// ---------------------------------------------------------------------------

void TestLoopOverride()
{
    const std::vector<float> d = { 0.25f, 0.25f };

    SpriteAnimInstance a;
    a.Bind(MakeAnim("loops", d, AnimDirection::Forward, true));
    a.SetLoopOverride(false);                // looping data played once
    a.Update(10.0f);
    CHECK(a.IsFinished());
    CHECK(a.GetCurrentFrameIndex() == 1);

    a.ClearLoopOverride();                   // back to the data's own setting
    a.Reset();
    a.Update(10.0f);
    CHECK(!a.IsFinished());
    CHECK(a.IsPlaying());

    SpriteAnimInstance b;
    b.Bind(MakeAnim("once", d, AnimDirection::Forward, false));
    b.SetLoopOverride(true);                 // play-once data looped
    CHECK(StepFrames(b, 0.25f, 5) == (std::vector<int>{ 1, 0, 1, 0, 1 }));
    CHECK(!b.IsFinished());
    b.ClearLoopOverride();
    b.Update(0.25f);
    CHECK(b.IsFinished());
}

void TestTimeScale()
{
    const std::vector<float> d = { 0.25f, 0.25f, 0.25f, 0.25f };
    SpriteAnimInstance inst;
    inst.Bind(MakeAnim("t", d));
    CHECK(inst.GetTimeScale() == 1.0f);

    inst.SetTimeScale(2.0f);
    CHECK(inst.GetTimeScale() == 2.0f);
    inst.Update(0.125f);                     // counts as 0.25
    CHECK(inst.GetCurrentFrameIndex() == 1);
    inst.Update(0.25f);                      // counts as 0.5
    CHECK(inst.GetCurrentFrameIndex() == 3);

    inst.SetTimeScale(0.5f);
    inst.Update(0.25f);                      // counts as 0.125
    CHECK(inst.GetCurrentFrameIndex() == 3);
    inst.Update(0.25f);
    CHECK(inst.GetCurrentFrameIndex() == 0);

    inst.SetTimeScale(0.0f);                 // frozen, but still "playing"
    for (int i = 0; i < 10; i++)
        inst.Update(100.0f);
    CHECK(inst.GetCurrentFrameIndex() == 0);
    CHECK(near(inst.GetTimer(), 0.0f));
    CHECK(inst.IsPlaying());

    inst.SetTimeScale(1.0f);
    inst.Update(0.25f);
    CHECK(inst.GetCurrentFrameIndex() == 1);
}

void TestPauseResume()
{
    SpriteAnimInstance inst;
    inst.Bind(MakeAnim("p", { 0.25f, 0.25f, 0.25f }));
    inst.Update(0.375f);
    CHECK(inst.GetCurrentFrameIndex() == 1);
    CHECK(near(inst.GetTimer(), 0.125f));

    inst.Pause();
    CHECK(!inst.IsPlaying());
    CHECK(!inst.IsFinished());
    inst.Update(5.0f);
    CHECK(inst.GetCurrentFrameIndex() == 1);
    CHECK(near(inst.GetTimer(), 0.125f));    // the place in the frame is kept

    inst.Play();
    CHECK(inst.IsPlaying());
    inst.Update(0.125f);
    CHECK(inst.GetCurrentFrameIndex() == 2);
}

void TestSeekAndStop()
{
    SpriteAnimInstance unbound;
    unbound.SeekFrame(3);                    // no data: no effect, no crash
    CHECK(unbound.GetCurrentFrameIndex() == 0);

    SpriteAnimInstance inst;
    inst.Bind(MakeAnim("s", { 0.25f, 0.25f, 0.25f, 0.25f }));
    inst.Update(0.125f);

    inst.SeekFrame(2);
    CHECK(inst.GetCurrentFrameIndex() == 2);
    CHECK(inst.GetCurrentSpriteId() == 102);
    CHECK(near(inst.GetTimer(), 0.0f));
    CHECK(!inst.IsPlaying());                // seeking pauses
    inst.Update(1.0f);
    CHECK(inst.GetCurrentFrameIndex() == 2);

    inst.SeekFrame(-5);
    CHECK(inst.GetCurrentFrameIndex() == 0);
    inst.SeekFrame(99);
    CHECK(inst.GetCurrentFrameIndex() == 3);

    inst.Play();                             // resume from the frame sought
    inst.Update(0.25f);
    CHECK(inst.GetCurrentFrameIndex() == 0);

    // Seeking clears "finished".
    SpriteAnimInstance once;
    once.Bind(MakeAnim("s_once", { 0.25f, 0.25f }, AnimDirection::Forward, false));
    once.Update(10.0f);
    CHECK(once.IsFinished());
    once.SeekFrame(0);
    CHECK(!once.IsFinished());
    CHECK(!once.IsPlaying());
    once.Play();
    once.Update(0.25f);
    CHECK(once.GetCurrentFrameIndex() == 1);
    CHECK(!once.IsFinished());

    // Stop: frame 0, not playing, not finished.
    inst.Update(0.375f);
    inst.Stop();
    CHECK(inst.GetCurrentFrameIndex() == 0);
    CHECK(near(inst.GetTimer(), 0.0f));
    CHECK(!inst.IsPlaying());
    CHECK(!inst.IsFinished());
}

// ---------------------------------------------------------------------------
// Callbacks
// ---------------------------------------------------------------------------

void TestEvents()
{
    const std::vector<float> d = { 0.25f, 0.25f, 0.25f, 0.25f };
    const Strings tags = { "start", "step", "", "hit" };

    Strings got;
    auto record = [&](const std::string& e) { got.push_back(e); };

    SpriteAnimInstance inst;
    inst.Bind(MakeAnim("e", d, AnimDirection::Forward, true, tags));
    CHECK(got.empty());                      // the starting frame is not "entered"

    inst.Update(0.125f, record);
    CHECK(got.empty());                      // still inside frame 0
    inst.Update(0.125f, record);
    CHECK(got == (Strings{ "step" }));       // entered frame 1
    inst.Update(0.125f, record);
    CHECK(got == (Strings{ "step" }));       // once per entry, not once per Update
    got.clear();

    inst.Update(0.375f, record);             // into frame 2 (no tag), then frame 3
    CHECK(got == (Strings{ "hit" }));
    got.clear();

    // One Update over several frames: every frame entered, in order.
    inst.Reset();
    inst.Update(1.0f, record);
    CHECK(got == (Strings{ "step", "hit", "start" }));
    CHECK(inst.GetCurrentFrameIndex() == 0);
    got.clear();

    // Two whole loops in one Update.
    inst.Reset();
    inst.Update(2.0f, record);
    CHECK(got == (Strings{ "step", "hit", "start", "step", "hit", "start" }));
    got.clear();

    // No callback given: nothing fires, nothing breaks.
    inst.Reset();
    inst.Update(1.0f);
    CHECK(got.empty());

    // Play once: each frame entered once, nothing for the end itself.
    SpriteAnimInstance once;
    int completions = 0;
    once.SetCompletionCallback([&](const std::string&) { completions++; });
    once.Bind(MakeAnim("e_once", d, AnimDirection::Forward, false, tags));
    once.Update(10.0f, record);
    CHECK(got == (Strings{ "step", "hit" }));
    CHECK(completions == 1);
    got.clear();

    // Reverse: 3 -> 2 -> 1 -> 0 -> 3.
    SpriteAnimInstance rev;
    rev.Bind(MakeAnim("e_rev", d, AnimDirection::Reverse, true, tags));
    rev.Update(1.0f, record);
    CHECK(got == (Strings{ "step", "start", "hit" }));
    got.clear();

    // PingPong: 0 -> 1 -> 2 -> 3 -> 2 -> 1 -> 0 -> 1.
    SpriteAnimInstance ping;
    ping.Bind(MakeAnim("e_ping", d, AnimDirection::PingPong, true, tags));
    ping.Update(1.75f, record);
    CHECK(got == (Strings{ "step", "hit", "step", "start", "step" }));
    got.clear();
}

void TestCallbacksThatChangeTheInstance()
{
    // An event callback binds a longer animation in the middle of a large
    // step. The step must stop there and leave the new animation at its start.
    auto small = MakeAnim("small", { 0.25f, 0.25f }, AnimDirection::Forward, true, { "", "swap" });
    auto large = MakeAnim("large", std::vector<float>(10, 0.25f), AnimDirection::Reverse, true);

    SpriteAnimInstance inst;
    inst.Bind(small);
    int calls = 0;
    inst.Update(1.0f, [&](const std::string&) { calls++; inst.Bind(large); });
    CHECK(calls == 1);
    CHECK(inst.GetData() == large);
    CHECK(inst.GetCurrentFrameIndex() == 9);
    CHECK(inst.GetCurrentSpriteId() == 109);
    CHECK(near(inst.GetTimer(), 0.0f));
    CHECK(inst.IsPlaying());

    // An event callback pauses: playback stays on the frame of the event.
    SpriteAnimInstance paused;
    paused.Bind(small);
    paused.Update(1.0f, [&](const std::string&) { paused.Pause(); });
    CHECK(paused.GetCurrentFrameIndex() == 1);
    CHECK(!paused.IsPlaying());

    // A completion callback restarts the animation: it fires once per pass.
    SpriteAnimInstance again;
    int completions = 0;
    again.SetCompletionCallback([&](const std::string&) { completions++; again.Reset(); });
    again.Bind(MakeAnim("again", { 0.25f, 0.25f }, AnimDirection::Forward, false));
    again.Update(10.0f);
    CHECK(completions == 1);
    CHECK(again.IsPlaying());
    CHECK(again.GetCurrentFrameIndex() == 0);
    again.Update(10.0f);
    CHECK(completions == 2);

    // A completion callback replaces itself while it runs.
    SpriteAnimInstance self;
    int first = 0, second = 0;
    self.SetCompletionCallback([&](const std::string&) {
        first++;
        self.SetCompletionCallback([&](const std::string&) { second++; });
    });
    self.Bind(MakeAnim("self", { 0.25f }, AnimDirection::Forward, false));
    self.Update(1.0f);
    CHECK(first == 1 && second == 0);
    self.Reset();
    self.Update(1.0f);
    CHECK(first == 1 && second == 1);

    // A looping animation never completes.
    SpriteAnimInstance loop;
    int loopDone = 0;
    loop.SetCompletionCallback([&](const std::string&) { loopDone++; });
    loop.Bind(MakeAnim("loop", { 0.25f, 0.25f }));
    loop.Update(100.0f);
    CHECK(loopDone == 0);
}

// ---------------------------------------------------------------------------
// Steps that must not hang or poison the timer
// ---------------------------------------------------------------------------

void TestBadInput()
{
    // Frames with no duration, looping: Update must return.
    SpriteAnimInstance zero;
    zero.Bind(MakeAnim("zero", { 0.0f, 0.0f, 0.0f }));
    zero.Update(1.0f);
    CHECK(zero.IsPlaying());
    CHECK(zero.GetCurrentFrameIndex() >= 0 && zero.GetCurrentFrameIndex() < 3);
    CHECK(zero.GetProgress() == 0.0f);

    SpriteAnimInstance negative;
    negative.Bind(MakeAnim("negative", { -1.0f, -1.0f }, AnimDirection::PingPong, true));
    negative.Update(1.0f);
    CHECK(negative.IsPlaying());

    // A zero-length frame between real ones is stepped over.
    SpriteAnimInstance mixed;
    mixed.Bind(MakeAnim("mixed", { 0.25f, 0.0f, 0.25f }));
    mixed.Update(0.25f);
    CHECK(mixed.GetCurrentFrameIndex() == 2);

    // Play-once with no durations ends at once.
    SpriteAnimInstance zeroOnce;
    zeroOnce.Bind(MakeAnim("zero_once", { 0.0f, 0.0f }, AnimDirection::Forward, false));
    zeroOnce.Update(0.0f);
    CHECK(zeroOnce.IsFinished());

    // An infinite or NaN step is ignored.
    SpriteAnimInstance inst;
    inst.Bind(MakeAnim("n", { 0.25f, 0.25f }));
    inst.Update(std::numeric_limits<float>::infinity());
    inst.Update(std::numeric_limits<float>::quiet_NaN());
    CHECK(inst.GetCurrentFrameIndex() == 0);
    CHECK(near(inst.GetTimer(), 0.0f));
    inst.Update(0.25f);
    CHECK(inst.GetCurrentFrameIndex() == 1);

    // No frames at all.
    SpriteAnimInstance none;
    none.Bind(MakeAnim("none", {}));
    none.Update(1.0f);
    none.SeekFrame(2);
    CHECK(none.GetCurrentSpriteId() == -1);
    CHECK(none.GetProgress() == 0.0f);
    SpriteAnimDrawState s;
    CHECK(!none.GetDrawState(s));
}

// ---------------------------------------------------------------------------
// Progress
// ---------------------------------------------------------------------------

// Plays a play-once animation in small steps and checks that the progress
// never goes down and ends at 1.
void CheckProgressRises(AnimDirection direction)
{
    SpriteAnimInstance inst;
    inst.Bind(MakeAnim("rise", { 0.25f, 0.5f, 0.125f, 0.25f }, direction, false));
    float last = inst.GetProgress();
    CHECK(last == 0.0f);
    bool rising = true;
    int steps = 0;
    while (!inst.IsFinished() && steps < 1000) {
        inst.Update(0.03125f);
        const float p = inst.GetProgress();
        if (p < last || p < 0.0f || p > 1.0f)
            rising = false;
        last = p;
        steps++;
    }
    CHECK(rising);
    CHECK(inst.IsFinished());
    CHECK(last == 1.0f);
}

void TestProgress()
{
    SpriteAnimInstance unbound;
    CHECK(unbound.GetProgress() == 0.0f);

    SpriteAnimInstance fwd;
    fwd.Bind(MakeAnim("f", { 0.25f, 0.5f, 0.25f }, AnimDirection::Forward, false));
    CHECK(fwd.GetProgress() == 0.0f);
    fwd.Update(0.125f);
    CHECK(near(fwd.GetProgress(), 0.125f));
    fwd.Update(0.375f);                      // frame 1, 0.25 into it
    CHECK(fwd.GetCurrentFrameIndex() == 1);
    CHECK(near(fwd.GetProgress(), 0.5f));
    fwd.Update(0.375f);                      // frame 2, 0.125 into it
    CHECK(near(fwd.GetProgress(), 0.875f));
    fwd.Update(5.0f);
    CHECK(fwd.IsFinished());
    CHECK(fwd.GetProgress() == 1.0f);        // finished is 1, whatever was left over

    // Progress does not need UpdateTotalDuration to have been called.
    auto raw = std::make_shared<SpriteAnimData>();
    raw->name = "raw";
    raw->frames.resize(2);
    raw->frames[0].duration = 0.25f;
    raw->frames[1].duration = 0.25f;
    SpriteAnimInstance rawInst;
    rawInst.Bind(raw);
    rawInst.Update(0.25f);
    CHECK(near(rawInst.GetProgress(), 0.5f));

    // Reverse counts from the end it starts on.
    SpriteAnimInstance rev;
    rev.Bind(MakeAnim("r", { 0.25f, 0.5f, 0.25f }, AnimDirection::Reverse, false));
    CHECK(rev.GetProgress() == 0.0f);
    rev.Update(0.5f);                        // frame 2 done, 0.25 into frame 1
    CHECK(rev.GetCurrentFrameIndex() == 1);
    CHECK(near(rev.GetProgress(), 0.5f));

    // PingPong: one pass is there and back, 0 1 2 1 0 = 1.25 s here.
    SpriteAnimInstance ping;
    ping.Bind(MakeAnim("p", { 0.25f, 0.25f, 0.25f }, AnimDirection::PingPong, false));
    ping.Update(0.25f);                      // frame 1 on the way up
    CHECK(near(ping.GetProgress(), 0.2f));
    ping.Update(0.5f);                       // frame 1 on the way down
    CHECK(ping.GetCurrentFrameIndex() == 1);
    CHECK(near(ping.GetProgress(), 0.6f));
    ping.Update(0.25f);                      // frame 0, last of the pass
    CHECK(near(ping.GetProgress(), 0.8f));

    CheckProgressRises(AnimDirection::Forward);
    CheckProgressRises(AnimDirection::Reverse);
    CheckProgressRises(AnimDirection::PingPong);
}

// ---------------------------------------------------------------------------
// Slices, flips, draw state
// ---------------------------------------------------------------------------

void TestSlicesFlipsDrawState()
{
    auto data = MakeAnim("s", { 0.25f, 0.25f, 0.25f });
    data->frames[1].pivotOffset = Vec2(3.0f, -4.0f);
    data->frames[2].spriteId = -1;           // a frame with nothing to draw

    AnimSlice hit;
    hit.name = "hitbox";
    hit.frameIndex = 1;
    hit.x = 4; hit.y = 5; hit.w = 6; hit.h = 7;
    data->slices.push_back(hit);
    AnimSlice hand;
    hand.name = "hand";
    hand.frameIndex = 0;
    hand.pivot = Vec2(2.0f, 9.0f);
    hand.hasPivot = true;
    data->slices.push_back(hand);

    CHECK(data->FindSlice("hitbox", 0) == nullptr);
    CHECK(data->FindSlice("hitbox", 1) != nullptr);
    CHECK(data->FindSlice("nothing", 1) == nullptr);
    const AnimSlice* found = data->FindSlice("hitbox", 1);
    CHECK(found && found->x == 4 && found->y == 5 && found->w == 6 && found->h == 7 && !found->hasPivot);

    SpriteAnimInstance unbound;
    CHECK(unbound.FindSlice("hitbox") == nullptr);
    SpriteAnimDrawState s;
    s.spriteId = 77;
    CHECK(!unbound.GetDrawState(s));
    CHECK(s.spriteId == -1);                 // reset to defaults on failure

    SpriteAnimInstance inst;
    inst.Bind(data);
    CHECK(inst.FindSlice("hitbox") == nullptr);          // frame 0
    const AnimSlice* h = inst.FindSlice("hand");
    CHECK(h && h->hasPivot && near(h->pivot, Vec2(2.0f, 9.0f)));

    CHECK(!inst.GetFlipX() && !inst.GetFlipY());
    CHECK(inst.GetDrawState(s));
    CHECK(s.spriteId == 100 && s.frameIndex == 0 && !s.flipX && !s.flipY);
    CHECK(near(s.pivotOffset, Vec2(0.0f, 0.0f)));
    CHECK(near(inst.GetCurrentPivotOffset(), Vec2(0.0f, 0.0f)));

    inst.SetFlipX(true);
    inst.Update(0.25f);                      // frame 1
    CHECK(inst.FindSlice("hitbox") != nullptr);
    CHECK(inst.FindSlice("hand") == h);                  // keyed on frame 0, still in effect
    CHECK(inst.GetFlipX() && !inst.GetFlipY());
    CHECK(inst.GetDrawState(s));
    CHECK(s.spriteId == 101 && s.frameIndex == 1 && s.flipX && !s.flipY);
    CHECK(near(s.pivotOffset, Vec2(3.0f, -4.0f)));
    CHECK(near(inst.GetCurrentPivotOffset(), Vec2(3.0f, -4.0f)));

    inst.SetFlipX(false);
    inst.SetFlipY(true);
    CHECK(inst.GetDrawState(s));
    CHECK(!s.flipX && s.flipY);

    inst.Reset();                            // flips are not playback state
    CHECK(inst.GetFlipY());

    inst.Update(0.5f);                       // frame 2 has sprite id -1
    CHECK(inst.GetCurrentFrameIndex() == 2);
    CHECK(!inst.GetDrawState(s));
}

// ---------------------------------------------------------------------------
// Manager: library and playback
// ---------------------------------------------------------------------------

void TestManagerLibrary()
{
    SpriteAnimManager m;
    CHECK(m.GetAnimationNames().empty());
    CHECK(!m.HasAnimation("idle"));
    CHECK(m.GetAnimationData("idle") == nullptr);
    CHECK(m.GetActiveName().empty());
    CHECK(m.GetCurrentSpriteId() == -1);
    CHECK(m.FindSlice("x") == nullptr);
    m.Update(1.0f);                          // nothing bound: nothing happens

    // AddAnimationData computes the total duration itself.
    auto walk = std::make_shared<SpriteAnimData>();
    walk->name = "walk";
    walk->frames.resize(2);
    walk->frames[0].duration = 0.25f;
    walk->frames[1].duration = 0.5f;
    m.AddAnimationData(walk);
    m.AddAnimationData(MakeAnim("idle", { 0.25f, 0.25f }));
    m.AddAnimationData(MakeAnim("attack", { 0.25f, 0.25f }));
    m.AddAnimationData(nullptr);             // ignored
    m.AddAnimationData(MakeAnim("", { 0.25f }));   // no name: ignored

    CHECK(m.HasAnimation("walk") && m.HasAnimation("idle") && m.HasAnimation("attack"));
    CHECK(m.GetAnimationNames() == (Strings{ "attack", "idle", "walk" }));
    CHECK(m.GetAnimationData("walk") == walk);
    CHECK(near(m.GetAnimationData("walk")->GetTotalDuration(), 0.75f));

    // Removing an animation that is not the active one updates the name list.
    CHECK(m.Play("idle"));
    m.RemoveAnimationData("attack");
    CHECK(!m.HasAnimation("attack"));
    CHECK(m.GetAnimationNames() == (Strings{ "idle", "walk" }));
    CHECK(m.GetActiveName() == "idle");
    CHECK(m.IsPlaying());

    // Removing the active one unbinds it.
    m.RemoveAnimationData("idle");
    CHECK(m.GetAnimationNames() == (Strings{ "walk" }));
    CHECK(m.GetActiveName().empty());
    CHECK(!m.IsPlaying());
    CHECK(m.GetCurrentSpriteId() == -1);

    m.RemoveAnimationData("never there");
    CHECK(m.GetAnimationNames() == (Strings{ "walk" }));

    CHECK(m.Play("walk"));
    m.ClearLibrary();
    CHECK(m.GetAnimationNames().empty());
    CHECK(!m.HasAnimation("walk"));
    CHECK(m.GetActiveName().empty());
    CHECK(!m.IsPlaying());
    CHECK(!m.Play("walk"));
}

void TestManagerPlayback()
{
    SpriteAnimManager m;
    m.AddAnimationData(MakeAnim("idle", { 0.25f, 0.25f, 0.25f }));
    m.AddAnimationData(MakeAnim("walk", { 0.25f, 0.25f }));

    CHECK(m.Play("idle"));
    CHECK(m.GetActiveName() == "idle");
    CHECK(m.IsPlaying());
    CHECK(!m.IsFinished());
    CHECK(m.GetCurrentFrameIndex() == 0);
    CHECK(m.GetCurrentSpriteId() == 100);

    m.Update(0.25f);
    CHECK(m.GetCurrentFrameIndex() == 1);
    CHECK(near(m.GetProgress(), 1.0f / 3.0f));

    // An unknown name fails cleanly and leaves the current animation alone.
    CHECK(!m.Play("nope"));
    CHECK(m.GetActiveName() == "idle");
    CHECK(m.IsPlaying());
    CHECK(m.GetCurrentFrameIndex() == 1);

    // restart = false keeps the place when the animation is already playing.
    CHECK(m.Play("idle", false));
    CHECK(m.GetCurrentFrameIndex() == 1);
    CHECK(m.Play("idle"));                   // restart = true
    CHECK(m.GetCurrentFrameIndex() == 0);

    // restart = false with another animation switches to it.
    m.Update(0.25f);
    CHECK(m.Play("walk", false));
    CHECK(m.GetActiveName() == "walk");
    CHECK(m.GetCurrentFrameIndex() == 0);

    // A start time.
    CHECK(m.Play("idle", true, 0.25f));
    m.Update(0.0f);
    CHECK(m.GetCurrentFrameIndex() == 1);

    // Events reach the callback through the manager.
    m.AddAnimationData(MakeAnim("ev", { 0.25f, 0.25f }, AnimDirection::Forward, true, { "a", "b" }));
    Strings got;
    CHECK(m.Play("ev"));
    m.Update(0.5f, [&](const std::string& e) { got.push_back(e); });
    CHECK(got == (Strings{ "b", "a" }));

    // Draw state and flips through the manager.
    SpriteAnimDrawState s;
    m.GetInstance().SetFlipX(true);
    CHECK(m.Play("walk"));
    CHECK(m.GetDrawState(s));
    CHECK(s.spriteId == 100 && s.frameIndex == 0 && s.flipX && !s.flipY);
    const SpriteAnimManager& cm = m;
    CHECK(cm.GetInstance().GetFlipX());

    // Play clears a loop override.
    m.GetInstance().SetLoopOverride(false);
    CHECK(m.Play("walk"));
    m.Update(10.0f);
    CHECK(!m.IsFinished());
}

void TestManagerFollowup()
{
    SpriteAnimManager m;
    m.AddAnimationData(MakeAnim("idle", { 0.25f, 0.25f, 0.25f }));
    m.AddAnimationData(MakeAnim("attack", { 0.25f, 0.25f }));   // looping data
    m.AddAnimationData(MakeAnim("land", { 0.25f }, AnimDirection::Forward, false));

    int completions = 0;
    std::string completedName;
    m.GetInstance().SetCompletionCallback([&](const std::string& n) { completions++; completedName = n; });

    CHECK(m.PlayWithFollowup("attack", "idle"));
    CHECK(m.GetActiveName() == "attack");
    m.Update(0.25f);
    CHECK(m.GetActiveName() == "attack");
    CHECK(m.GetCurrentFrameIndex() == 1);
    CHECK(completions == 0);

    m.Update(0.375f);                        // attack ends with 0.125 left over
    CHECK(completions == 1);
    CHECK(completedName == "attack");
    CHECK(m.GetActiveName() == "idle");
    CHECK(m.IsPlaying());
    CHECK(!m.IsFinished());
    CHECK(m.GetCurrentFrameIndex() == 0);
    CHECK(near(m.GetInstance().GetTimer(), 0.125f));   // carried into idle

    m.Update(0.125f);
    CHECK(m.GetCurrentFrameIndex() == 1);
    m.Update(10.0f);                         // idle loops: the override is gone
    CHECK(m.GetActiveName() == "idle");
    CHECK(m.IsPlaying());
    CHECK(completions == 1);

    // Chain of two: each followup is asked for when the one before ends.
    CHECK(m.PlayWithFollowup("attack", "land"));
    m.Update(0.5f);
    CHECK(m.GetActiveName() == "land");
    CHECK(completions == 2);
    m.Update(0.25f);                         // land is play-once data, no followup
    CHECK(m.IsFinished());
    CHECK(m.GetActiveName() == "land");
    CHECK(completions == 3);
    m.Update(1.0f);
    CHECK(completions == 3);

    // Play cancels a pending followup.
    CHECK(m.PlayWithFollowup("attack", "idle"));
    CHECK(m.Play("attack"));
    m.Update(10.0f);
    CHECK(m.GetActiveName() == "attack");
    CHECK(m.IsPlaying());

    // A followup that does not exist: the first animation stays finished.
    CHECK(m.PlayWithFollowup("attack", "nope"));
    m.Update(10.0f);
    CHECK(m.GetActiveName() == "attack");
    CHECK(m.IsFinished());
    CHECK(m.GetCurrentFrameIndex() == 1);

    // A first name that does not exist changes nothing: idle keeps looping.
    CHECK(m.Play("idle"));
    CHECK(!m.PlayWithFollowup("nope", "attack"));
    m.Update(10.0f);
    CHECK(m.GetActiveName() == "idle");
    CHECK(m.IsPlaying());
    CHECK(!m.IsFinished());
}

// ---------------------------------------------------------------------------
// Aseprite JSON
// ---------------------------------------------------------------------------

// Array form, as Aseprite writes it with "Array" chosen in the export dialog.
const char* const kArrayJson = R"JSON(
{
  "frames": [
    { "filename": "sprites/hero 0.aseprite", "frame": { "x": 0,   "y": 0, "w": 32, "h": 32 }, "duration": 100 },
    { "filename": "sprites/hero 1.aseprite", "frame": { "x": 32,  "y": 0, "w": 32, "h": 32 }, "duration": 200 },
    { "filename": "sprites/hero 2.aseprite", "frame": { "x": 64,  "y": 0, "w": 32, "h": 32 }, "duration": 100 },
    { "filename": "sprites/hero 3.aseprite", "frame": { "x": 96,  "y": 0, "w": 32, "h": 32 }, "duration": 50 },
    { "filename": "sprites/hero 4.aseprite", "frame": { "x": 128, "y": 0, "w": 32, "h": 32 }, "duration": 50 },
    { "filename": "sprites\\hero 5.aseprite", "frame": { "x": 160, "y": 0, "w": 32, "h": 32 } }
  ],
  "meta": {
    "app": "https://www.aseprite.org/",
    "image": "hero.png",
    "size": { "w": 192, "h": 32 },
    "frameTags": [
      { "name": "idle",   "from": 0, "to": 1, "direction": "forward" },
      { "name": "walk",   "from": 2, "to": 4, "direction": "pingpong", "repeat": "0" },
      { "name": "attack", "from": 3, "to": 5, "direction": "reverse", "repeat": "1" },
      { "name": "fall",   "from": 5, "to": 4 },
      { "name": "twice",  "from": 0, "to": 0, "repeat": 2 },
      { "name": "wide",   "from": -3, "to": 99 }
    ],
    "slices": [
      { "name": "hitbox", "color": "#0000ffff", "keys": [
          { "frame": 2, "bounds": { "x": 1, "y": 2, "w": 10, "h": 20 } },
          { "frame": 4, "bounds": { "x": 3, "y": 4, "w": 12, "h": 22 }, "pivot": { "x": 6, "y": 11 } }
      ] },
      { "name": "hand", "keys": [ { "frame": 0, "bounds": { "x": 7, "y": 8, "w": 2, "h": 2 } } ] }
    ]
  }
}
)JSON";

// Hash form. The member order is the frame order; "hero 10" must stay last,
// after "hero 9", which a sorted map would not keep.
const char* const kHashJson = R"JSON(
{
  "frames": {
    "hero 0.png":  { "frame": { "x": 0, "y": 0, "w": 8, "h": 8 }, "duration": 100 },
    "hero 1.png":  { "frame": { "x": 0, "y": 0, "w": 8, "h": 8 }, "duration": 100 },
    "hero 2.png":  { "frame": { "x": 0, "y": 0, "w": 8, "h": 8 }, "duration": 100 },
    "hero 3.png":  { "frame": { "x": 0, "y": 0, "w": 8, "h": 8 }, "duration": 100 },
    "hero 4.png":  { "frame": { "x": 0, "y": 0, "w": 8, "h": 8 }, "duration": 100 },
    "hero 5.png":  { "frame": { "x": 0, "y": 0, "w": 8, "h": 8 }, "duration": 100 },
    "hero 6.png":  { "frame": { "x": 0, "y": 0, "w": 8, "h": 8 }, "duration": 100 },
    "hero 7.png":  { "frame": { "x": 0, "y": 0, "w": 8, "h": 8 }, "duration": 100 },
    "hero 8.png":  { "frame": { "x": 0, "y": 0, "w": 8, "h": 8 }, "duration": 100 },
    "hero 9.png":  { "frame": { "x": 0, "y": 0, "w": 8, "h": 8 }, "duration": 250 },
    "hero 10.png": { "frame": { "x": 0, "y": 0, "w": 8, "h": 8 }, "duration": 500 }
  },
  "meta": {
    "frameTags": [
      { "name": "run",  "from": 0, "to": 8,  "direction": "forward" },
      { "name": "tail", "from": 9, "to": 10, "direction": "reverse" }
    ],
    "slices": [
      { "name": "foot", "keys": [ { "frame": 10, "bounds": { "x": 1, "y": 1, "w": 2, "h": 2 } } ] }
    ]
  }
}
)JSON";

// The lookup a program would give: "hero N" -> 10 + N, -1 for anything else.
int HeroLookup(const std::string& name)
{
    if (name.compare(0, 5, "hero ") != 0)
        return -1;
    return 10 + std::atoi(name.c_str() + 5);
}

void TestJsonArrayForm()
{
    SpriteAnimManager m;
    Strings asked;
    const int count = m.LoadFromAsepriteJsonString(kArrayJson,
        [&](const std::string& n) { asked.push_back(n); return HeroLookup(n); });
    CHECK(count == 6);
    CHECK(m.GetAnimationNames() == (Strings{ "attack", "fall", "idle", "twice", "walk", "wide" }));

    // The lookup gets each frame's name once, in sheet order, folder and
    // extension removed.
    CHECK(asked == (Strings{ "hero 0", "hero 1", "hero 2", "hero 3", "hero 4", "hero 5" }));

    auto idle = m.GetAnimationData("idle");
    CHECK(idle != nullptr);
    if (idle) {
        CHECK(idle->name == "idle");
        CHECK(idle->GetFrameCount() == 2);
        CHECK(idle->direction == AnimDirection::Forward);
        CHECK(idle->looping);
        CHECK(idle->frames[0].spriteId == 10 && idle->frames[1].spriteId == 11);
        CHECK(near(idle->frames[0].duration, 0.1f));     // milliseconds -> seconds
        CHECK(near(idle->frames[1].duration, 0.2f));
        CHECK(near(idle->GetTotalDuration(), 0.3f));
        const AnimSlice* hand = idle->FindSlice("hand", 0);
        CHECK(hand && hand->x == 7 && hand->y == 8 && hand->w == 2 && hand->h == 2 && !hand->hasPivot);
        CHECK(idle->FindSlice("hitbox", 0) == nullptr);
    }

    auto walk = m.GetAnimationData("walk");
    CHECK(walk != nullptr);
    if (walk) {
        CHECK(walk->GetFrameCount() == 3);
        CHECK(walk->direction == AnimDirection::PingPong);
        CHECK(walk->looping);                            // "repeat": "0" is infinite
        CHECK(walk->frames[0].spriteId == 12 && walk->frames[2].spriteId == 14);
        // Slice frames are counted from the tag's first frame.
        const AnimSlice* a = walk->FindSlice("hitbox", 0);
        CHECK(a && a->x == 1 && a->y == 2 && a->w == 10 && a->h == 20 && !a->hasPivot);
        const AnimSlice* b = walk->FindSlice("hitbox", 2);
        CHECK(b && b->x == 3 && b->w == 12 && b->hasPivot && near(b->pivot, Vec2(6.0f, 11.0f)));
        CHECK(walk->FindSlice("hitbox", 1) == a);        // a key holds until the next one
        // "hand" is keyed on sheet frame 0 only: it is carried into every tag.
        const AnimSlice* carried = walk->FindSlice("hand", 0);
        CHECK(carried && carried->x == 7 && carried->frameIndex == 0);
        CHECK(walk->FindSlice("hand", 2) == carried);
    }

    auto attack = m.GetAnimationData("attack");
    CHECK(attack != nullptr);
    if (attack) {
        CHECK(attack->GetFrameCount() == 3);
        CHECK(attack->direction == AnimDirection::Reverse);
        CHECK(!attack->looping);                         // "repeat": "1" is play once
        CHECK(attack->repeatCount == 1);
        CHECK(attack->frames[0].spriteId == 13 && attack->frames[2].spriteId == 15);
        CHECK(near(attack->frames[2].duration, 0.1f));   // no "duration": 100 ms
        CHECK(attack->FindSlice("hitbox", 1) != nullptr);
    }

    auto fall = m.GetAnimationData("fall");              // from > to: swapped, reverse
    CHECK(fall != nullptr);
    if (fall) {
        CHECK(fall->GetFrameCount() == 2);
        CHECK(fall->direction == AnimDirection::Reverse);
        CHECK(fall->frames[0].spriteId == 14 && fall->frames[1].spriteId == 15);
    }

    auto twice = m.GetAnimationData("twice");            // numeric repeat
    CHECK(twice && !twice->looping && twice->GetFrameCount() == 1);
    CHECK(twice && twice->repeatCount == 2);

    auto wide = m.GetAnimationData("wide");              // range clamped to the sheet
    CHECK(wide && wide->GetFrameCount() == 6);

    // Loaded animations play.
    CHECK(m.Play("attack"));
    CHECK(m.GetCurrentSpriteId() == 15);                 // reverse starts on its last frame
    m.Update(0.1f + 0.05f + 0.01f);
    CHECK(m.GetCurrentSpriteId() == 13);
    // Sheet frame 3: the hitbox key of sheet frame 2 is the one in effect.
    CHECK(m.FindSlice("hitbox") != nullptr && m.FindSlice("hitbox")->x == 1);
    m.Update(1.0f);
    CHECK(m.IsFinished());
    CHECK(m.GetCurrentSpriteId() == 13);

    // A second load adds to the library and replaces by name.
    const int again = m.LoadFromAsepriteJsonString(
        R"({ "frames": [ { "filename": "x.png", "duration": 40 } ],
             "meta": { "frameTags": [ { "name": "idle", "from": 0, "to": 0 } ] } })");
    CHECK(again == 1);
    CHECK(m.GetAnimationNames().size() == 6);
    CHECK(m.GetAnimationData("idle")->GetFrameCount() == 1);
    CHECK(m.GetAnimationData("idle")->frames[0].spriteId == 0);   // no lookup: position
    CHECK(m.HasAnimation("walk"));
}

void TestJsonHashForm()
{
    SpriteAnimManager m;
    CHECK(m.LoadFromAsepriteJsonString(kHashJson, HeroLookup, "hash test") == 2);
    CHECK(m.GetAnimationNames() == (Strings{ "run", "tail" }));

    auto run = m.GetAnimationData("run");
    CHECK(run != nullptr);
    if (run) {
        CHECK(run->GetFrameCount() == 9);
        bool inOrder = true;
        for (int i = 0; i < run->GetFrameCount(); i++)
            if (run->frames[(size_t)i].spriteId != 10 + i) inOrder = false;
        CHECK(inOrder);
        CHECK(near(run->GetTotalDuration(), 0.9f));
    }

    auto tail = m.GetAnimationData("tail");
    CHECK(tail != nullptr);
    if (tail) {
        CHECK(tail->GetFrameCount() == 2);
        CHECK(tail->direction == AnimDirection::Reverse);
        CHECK(tail->frames[0].spriteId == 19);           // "hero 9"
        CHECK(tail->frames[1].spriteId == 20);           // "hero 10", file order kept
        CHECK(near(tail->frames[0].duration, 0.25f));
        CHECK(near(tail->frames[1].duration, 0.5f));
        CHECK(tail->FindSlice("foot", 1) != nullptr);
        CHECK(tail->FindSlice("foot", 0) == nullptr);
    }

    // No lookup: the sprite id is the frame's position in the sheet.
    SpriteAnimManager plain;
    CHECK(plain.LoadFromAsepriteJsonString(kHashJson) == 2);
    auto plainTail = plain.GetAnimationData("tail");
    CHECK(plainTail && plainTail->frames[0].spriteId == 9 && plainTail->frames[1].spriteId == 10);

    // Names the sheet does not have come back as -1 and are kept that way.
    SpriteAnimManager missing;
    CHECK(missing.LoadFromAsepriteJsonString(kHashJson, [](const std::string&) { return -1; }) == 2);
    CHECK(missing.GetAnimationData("run")->frames[0].spriteId == -1);
    CHECK(missing.Play("run"));
    SpriteAnimDrawState s;
    CHECK(!missing.GetDrawState(s));
}

void TestJsonNoTags()
{
    // No "meta" at all: one looping animation, "default", from every frame.
    SpriteAnimManager m;
    const int count = m.LoadFromAsepriteJsonString(
        R"({ "frames": { "a.png": { "duration": 100 }, "b.png": { "duration": 300 }, "c.png": {} } })");
    CHECK(count == 1);
    auto def = m.GetAnimationData("default");
    CHECK(def != nullptr);
    if (def) {
        CHECK(def->GetFrameCount() == 3);
        CHECK(def->looping);
        CHECK(def->direction == AnimDirection::Forward);
        CHECK(near(def->GetTotalDuration(), 0.5f));
        CHECK(def->frames[0].spriteId == 0 && def->frames[2].spriteId == 2);
    }

    // "meta" with slices but no frameTags: slices land on "default".
    SpriteAnimManager s;
    CHECK(s.LoadFromAsepriteJsonString(
        R"({ "frames": [ { "filename": "a" }, { "filename": "b" } ],
             "meta": { "slices": [ { "name": "box", "keys": [
                 { "frame": 1, "bounds": { "x": 1, "y": 2, "w": 3, "h": 4 } },
                 { "frame": 7, "bounds": { "x": 0, "y": 0, "w": 1, "h": 1 } } ] } ] } })") == 1);
    auto sd = s.GetAnimationData("default");
    CHECK(sd && sd->slices.size() == 1);     // the key for frame 7 is outside the sheet
    CHECK(sd && sd->FindSlice("box", 1) != nullptr);

    // An empty frameTags list is what Aseprite writes for a sheet without
    // tags: the same "default" animation as with no frameTags member.
    SpriteAnimManager e;
    CHECK(e.LoadFromAsepriteJsonString(
        R"({ "frames": [ { "filename": "a" }, { "filename": "b" } ], "meta": { "frameTags": [] } })") == 1);
    CHECK(e.GetAnimationNames() == (Strings{ "default" }));
    auto ed = e.GetAnimationData("default");
    CHECK(ed && ed->GetFrameCount() == 2 && ed->looping);
}

void TestJsonFailures()
{
    SpriteAnimManager m;
    m.AddAnimationData(MakeAnim("keep", { 0.25f, 0.25f }));
    CHECK(m.Play("keep"));

    const char* const bad[] = {
        "",
        "   ",
        "{ this is not json",
        "{ \"frames\": [ { \"filename\": \"a\" } ",              // cut short
        "null",
        "42",
        "\"frames\"",
        "[1, 2, 3]",
        "{}",
        "{ \"frames\": 5 }",
        "{ \"frames\": [] }",
        "{ \"frames\": {} }",
        "{ \"frames\": [1, 2] }",
        "{ \"frames\": [ { \"filename\": 7 } ] }",
        "{ \"frames\": [ { \"filename\": \"a\", \"duration\": \"fast\" } ] }",
        "{ \"frames\": { \"a\": 3 } }",
        "{ \"frames\": [ { \"filename\": \"a\" } ], \"meta\": { \"frameTags\": [5] } }",
        "{ \"frames\": [ { \"filename\": \"a\" } ], \"meta\": { \"frameTags\": [ { \"name\": \"x\", \"from\": \"zero\" } ] } }",
        "{ \"frames\": [ { \"filename\": \"a\" } ], \"meta\": { \"frameTags\": [ { \"name\": 9 } ] } }",
        "{ \"frames\": [ { \"filename\": \"a\" } ], \"meta\": { \"frameTags\": [ { \"name\": \"x\", \"direction\": 1 } ] } }",
        "{ \"frames\": [ { \"filename\": \"a\" } ], \"meta\": { \"slices\": [3], \"frameTags\": [ { \"name\": \"x\" } ] } }",
        "{ \"frames\": [ { \"filename\": \"a\" } ], \"meta\": { \"slices\": [ { \"name\": \"s\", \"keys\": [ { \"frame\": \"one\" } ] } ] } }",
        "{ \"frames\": [ { \"filename\": \"a\" } ], \"meta\": { \"slices\": [ { \"name\": \"s\", \"keys\": [ { \"bounds\": 4 } ] } ] } }",
    };

    int failures = 0, total = 0;
    for (const char* text : bad) {
        total++;
        if (m.LoadFromAsepriteJsonString(text, HeroLookup, "bad document") == 0)
            failures++;
        else
            std::printf("  loaded, but must fail: %s\n", text);
    }
    CHECK(failures == total);

    // A document that goes wrong at its second tag adds nothing, not even the first.
    CHECK(m.LoadFromAsepriteJsonString(
        "{ \"frames\": [ { \"filename\": \"a\" } ], \"meta\": { \"frameTags\": ["
        " { \"name\": \"good\", \"from\": 0, \"to\": 0 }, { \"name\": \"bad\", \"to\": [] } ] } }") == 0);
    CHECK(!m.HasAnimation("good"));

    // The library and the playing animation are as they were.
    CHECK(m.GetAnimationNames() == (Strings{ "keep" }));
    CHECK(m.GetActiveName() == "keep");
    CHECK(m.IsPlaying());
    m.Update(0.25f);
    CHECK(m.GetCurrentFrameIndex() == 1);

    // Unknown names.
    CHECK(!m.Play("missing"));
    CHECK(!m.PlayWithFollowup("missing", "keep"));
    CHECK(!m.HasAnimation("missing"));
    CHECK(m.GetAnimationData("missing") == nullptr);
    m.RemoveAnimationData("missing");
    CHECK(m.GetActiveName() == "keep");
    CHECK(m.IsPlaying());
}

void TestJsonFromFile(const std::string& scratch)
{
    SpriteAnimManager m;
    CHECK(m.LoadFromAsepriteJson(scratch + "/no_such_file_here.json", HeroLookup) == 0);
    CHECK(m.GetAnimationNames().empty());

    const std::string path = scratch + "/sprite_anim_test_sheet.json";
    {
        std::ofstream out(path, std::ios::binary);
        out << kArrayJson;
    }
    CHECK(m.LoadFromAsepriteJson(path, HeroLookup) == 6);
    CHECK(m.HasAnimation("walk"));
    CHECK(m.GetAnimationData("idle") && m.GetAnimationData("idle")->frames[1].spriteId == 11);

    const std::string badPath = scratch + "/sprite_anim_test_bad.json";
    {
        std::ofstream out(badPath, std::ios::binary);
        out << "{ not json";
    }
    SpriteAnimManager b;
    CHECK(b.LoadFromAsepriteJson(badPath) == 0);
    CHECK(b.GetAnimationNames().empty());

    std::remove(path.c_str());
    std::remove(badPath.c_str());
}

#if defined(SPRITE_ANIM_TEST_SYS_LOG)
// The manager's lines must have reached the log file through sys_log.
void CheckLogFile(const std::string& logPath)
{
    Log::close();
    std::ifstream in(logPath, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    const std::string log = text.str();
    CHECK(log.find("animation 'missing' not found") != std::string::npos);
    CHECK(log.find("JSON error in bad document") != std::string::npos);
    CHECK(log.find("loaded anim 'walk' [2-4] 3 frames dir=pingpong repeat=forever") != std::string::npos);
    CHECK(log.find("loaded anim 'twice' [0-0] 1 frames dir=forward repeat=2") != std::string::npos);
    CHECK(log.find("cannot open JSON") != std::string::npos);
}
#endif

} // namespace

// ---------------------------------------------------------------------------
// Repeat counts
// ---------------------------------------------------------------------------

static void TestRepeatCount()
{
    // Three passes of two frames, then finished on the last frame.
    auto data = MakeAnim("r3", { 0.25f, 0.25f }, AnimDirection::Forward, false);
    data->repeatCount = 3;
    SpriteAnimInstance inst;
    int completions = 0;
    inst.SetCompletionCallback([&](const std::string&) { completions++; });
    inst.Bind(data);
    CHECK(StepFrames(inst, 0.25f, 5) == (std::vector<int>{ 1, 0, 1, 0, 1 }));
    CHECK(inst.IsPlaying() && !inst.IsFinished() && completions == 0);
    inst.Update(0.25f);                          // the end of the third pass
    CHECK(inst.IsFinished() && !inst.IsPlaying());
    CHECK(inst.GetCurrentFrameIndex() == 1);
    CHECK(completions == 1);
    CHECK(near(inst.GetProgress(), 1.0f));
    inst.Update(5.0f);
    CHECK(completions == 1 && inst.GetCurrentFrameIndex() == 1);

    // Reset starts the count again.
    inst.Reset();
    inst.Update(1.25f);                          // five frame times: still in pass three
    CHECK(inst.IsPlaying() && inst.GetCurrentFrameIndex() == 1);
    inst.Update(0.25f);
    CHECK(inst.IsFinished() && completions == 2);

    // One large step covers every pass and fires the events of each.
    auto ev = MakeAnim("r2e", { 0.25f, 0.25f }, AnimDirection::Forward, false, { "a", "b" });
    ev->repeatCount = 2;
    SpriteAnimInstance evi;
    Strings got;
    evi.Bind(ev);
    evi.Update(100.0f, [&](const std::string& e) { got.push_back(e); });
    CHECK(got == (Strings{ "b", "a", "b" }));
    CHECK(evi.IsFinished());

    // A loop override of false is one pass, whatever the count; true is for ever.
    SpriteAnimInstance once;
    once.Bind(data);
    once.SetLoopOverride(false);
    once.Update(0.5f);
    CHECK(once.IsFinished() && once.GetCurrentFrameIndex() == 1);
    SpriteAnimInstance forever;
    forever.Bind(data);
    forever.SetLoopOverride(true);
    forever.Update(0.25f * 7.0f);
    CHECK(forever.IsPlaying() && forever.GetCurrentFrameIndex() == 1);

    // Reverse: 2, 1, 0, then round again, resting on frame 0.
    auto rev = MakeAnim("rev2", { 0.25f, 0.25f, 0.25f }, AnimDirection::Reverse, false);
    rev->repeatCount = 2;
    SpriteAnimInstance ri;
    ri.Bind(rev);
    CHECK(ri.GetCurrentFrameIndex() == 2);
    CHECK(StepFrames(ri, 0.25f, 5) == (std::vector<int>{ 1, 0, 2, 1, 0 }));
    CHECK(ri.IsPlaying());
    ri.Update(0.25f);
    CHECK(ri.IsFinished() && ri.GetCurrentFrameIndex() == 0);

    // PingPong counts one-way runs, as Aseprite does. Its own tests expect,
    // for frames 0..2: repeat 3 plays 0, 1, 2, 1, 0, 1, 2.
    // Returns the frames shown, starting frame first, until the animation ends.
    auto shown = [](AnimDirection dir, int frames, int repeat) {
        auto data = MakeAnim("p", std::vector<float>((size_t)frames, 0.25f), dir, false);
        data->repeatCount = repeat;
        SpriteAnimInstance inst;
        inst.Bind(data);
        std::vector<int> out{ inst.GetCurrentFrameIndex() };
        for (int i = 0; i < 40 && !inst.IsFinished(); i++) {
            inst.Update(0.25f);
            if (!inst.IsFinished())
                out.push_back(inst.GetCurrentFrameIndex());
        }
        CHECK(inst.IsFinished());
        CHECK(inst.GetCurrentFrameIndex() == out.back());        // rests on the last frame shown
        return out;
    };
    CHECK(shown(AnimDirection::PingPong, 3, 1) == (std::vector<int>{ 0, 1, 2 }));
    CHECK(shown(AnimDirection::PingPong, 3, 2) == (std::vector<int>{ 0, 1, 2, 1, 0 }));
    CHECK(shown(AnimDirection::PingPong, 3, 3) == (std::vector<int>{ 0, 1, 2, 1, 0, 1, 2 }));
    CHECK(shown(AnimDirection::PingPong, 3, 4) == (std::vector<int>{ 0, 1, 2, 1, 0, 1, 2, 1, 0 }));
    CHECK(shown(AnimDirection::PingPong, 2, 2) == (std::vector<int>{ 0, 1, 0 }));
    CHECK(shown(AnimDirection::PingPong, 2, 3) == (std::vector<int>{ 0, 1, 0, 1 }));
    // 0, the default, is "once": there and back for PingPong, the frames once otherwise.
    CHECK(shown(AnimDirection::PingPong, 3, 0) == (std::vector<int>{ 0, 1, 2, 1, 0 }));
    CHECK(shown(AnimDirection::Forward, 3, 0) == (std::vector<int>{ 0, 1, 2 }));
    CHECK(shown(AnimDirection::Forward, 3, 2) == (std::vector<int>{ 0, 1, 2, 0, 1, 2 }));
    CHECK(shown(AnimDirection::Reverse, 3, 0) == (std::vector<int>{ 2, 1, 0 }));
    CHECK(shown(AnimDirection::Forward, 3, -5) == (std::vector<int>{ 0, 1, 2 }));

    // The completion callback fires once for an odd PingPong count, on the last frame.
    auto ping = MakeAnim("ping3", { 0.25f, 0.25f, 0.25f }, AnimDirection::PingPong, false);
    ping->repeatCount = 3;
    SpriteAnimInstance pi;
    int pingDone = 0;
    pi.SetCompletionCallback([&](const std::string&) { pingDone++; });
    pi.Bind(ping);
    pi.Update(100.0f);
    CHECK(pi.IsFinished() && pi.GetCurrentFrameIndex() == 2 && pingDone == 1);
    CHECK(near(pi.GetProgress(), 1.0f));

    // A loop override of false is "once" for PingPong too: there and back.
    SpriteAnimInstance po;
    po.Bind(ping);
    po.SetLoopOverride(false);
    CHECK(StepFrames(po, 0.25f, 4) == (std::vector<int>{ 1, 2, 1, 0 }));
    CHECK(po.IsPlaying());
    po.Update(0.25f);
    CHECK(po.IsFinished() && po.GetCurrentFrameIndex() == 0);

    // The count is ignored while looping is true.
    auto loop = MakeAnim("loop", { 0.25f, 0.25f }, AnimDirection::Forward, true);
    loop->repeatCount = 2;
    SpriteAnimInstance li;
    li.Bind(loop);
    li.Update(0.25f * 9.0f);
    CHECK(li.IsPlaying() && li.GetCurrentFrameIndex() == 1);

    // From JSON: "repeat" as a string and as a number, through the manager.
    SpriteAnimManager m;
    CHECK(m.LoadFromAsepriteJsonString(R"({
      "frames": [ { "filename": "a", "duration": 250 }, { "filename": "b", "duration": 250 } ],
      "meta": { "frameTags": [
        { "name": "three", "from": 0, "to": 1, "repeat": "3" },
        { "name": "two",   "from": 0, "to": 1, "repeat": 2 },
        { "name": "ever",  "from": 0, "to": 1 },
        { "name": "zero",  "from": 0, "to": 1, "repeat": 0 },
        { "name": "odd",   "from": 0, "to": 1, "repeat": "soon" },
        { "name": "huge",  "from": 0, "to": 1, "repeat": "99999999999999999999" } ] } })") == 6);
    CHECK(m.GetAnimationData("three")->repeatCount == 3 && !m.GetAnimationData("three")->looping);
    CHECK(m.GetAnimationData("two")->repeatCount == 2 && !m.GetAnimationData("two")->looping);
    CHECK(m.GetAnimationData("ever")->looping);
    CHECK(m.GetAnimationData("zero")->looping);
    CHECK(m.GetAnimationData("odd")->repeatCount == 0 && !m.GetAnimationData("odd")->looping);   // once
    CHECK(m.GetAnimationData("huge")->repeatCount == 1000000);
    CHECK(m.Play("three"));
    m.Update(1.25f);
    CHECK(m.IsPlaying());
    m.Update(0.25f);
    CHECK(m.IsFinished());

    // PlayWithFollowup plays the first animation once, whatever its count.
    CHECK(m.PlayWithFollowup("three", "ever"));
    m.Update(0.5f);
    CHECK(m.GetActiveName() == "ever" && m.IsPlaying());
}

// ---------------------------------------------------------------------------
// The starting frame's event
// ---------------------------------------------------------------------------

static void TestStartEvent()
{
    auto data = MakeAnim("s", { 0.25f, 0.25f }, AnimDirection::Forward, true, { "first", "second" });
    Strings got;
    auto record = [&](const std::string& e) { got.push_back(e); };

    // Off by default: the starting frame is not "entered".
    SpriteAnimInstance off;
    CHECK(!off.GetFireStartEvent());
    off.Bind(data);
    off.Update(0.0f, record);
    off.Update(0.25f, record);
    CHECK(got == (Strings{ "second" }));
    got.clear();

    // On: the first Update fires it, once, before any step.
    SpriteAnimInstance on;
    on.SetFireStartEvent(true);
    CHECK(on.GetFireStartEvent());
    on.Bind(data);
    on.Update(0.0f, record);
    CHECK(got == (Strings{ "first" }));
    on.Update(0.0f, record);
    CHECK(got == (Strings{ "first" }));
    on.Update(0.5f, record);                      // on to frame 1 and round to frame 0
    CHECK(got == (Strings{ "first", "second", "first" }));
    got.clear();

    // In one large first step it comes before the frames stepped over.
    on.Reset();
    on.Update(0.25f, record);
    CHECK(got == (Strings{ "first", "second" }));
    got.clear();

    // A reverse animation starts on its last frame.
    SpriteAnimInstance rev;
    rev.SetFireStartEvent(true);
    rev.Bind(MakeAnim("sr", { 0.25f, 0.25f }, AnimDirection::Reverse, true, { "first", "second" }));
    rev.Update(0.0f, record);
    CHECK(got == (Strings{ "second" }));
    got.clear();

    // Seeking and stopping are not starts.
    on.SeekFrame(0);
    on.Play();
    on.Update(0.0f, record);
    on.Stop();
    on.Play();
    on.Update(0.0f, record);
    CHECK(got.empty());

    // An Update with no callback uses the start up: it does not fire later.
    on.Reset();
    on.Update(0.0f);
    on.Update(0.0f, record);
    CHECK(got.empty());

    // A paused instance fires when it is played and updated.
    on.Reset();
    on.Pause();
    on.Update(0.25f, record);
    CHECK(got.empty());
    on.Play();
    on.Update(0.0f, record);
    CHECK(got == (Strings{ "first" }));
    got.clear();

    // The callback may bind other data: the step stops there.
    auto other = MakeAnim("other", { 0.25f, 0.25f, 0.25f });
    SpriteAnimInstance swap;
    swap.SetFireStartEvent(true);
    swap.Bind(data);
    swap.Update(10.0f, [&](const std::string&) { swap.Bind(other); });
    CHECK(swap.GetData() == other && swap.GetCurrentFrameIndex() == 0 && near(swap.GetTimer(), 0.0f));

    // Through the manager: Play is a start, also of the same animation again.
    SpriteAnimManager m;
    m.GetInstance().SetFireStartEvent(true);
    m.AddAnimationData(data);
    CHECK(m.Play("s"));
    m.Update(0.0f, record);
    CHECK(got == (Strings{ "first" }));
    CHECK(m.Play("s"));
    m.Update(0.0f, record);
    CHECK(got == (Strings{ "first", "first" }));
    CHECK(m.Play("s", false));                    // already playing: not a start
    m.Update(0.0f, record);
    CHECK(got == (Strings{ "first", "first" }));
}

// ---------------------------------------------------------------------------
// A stalled frame on a looping animation
// ---------------------------------------------------------------------------

static void TestStallSkipsWholeLoops()
{
    // Four frames of 0.25: one pass is exactly 1 second.
    const std::vector<float> d = { 0.25f, 0.25f, 0.25f, 0.25f };
    const Strings tags = { "a", "b", "c", "d" };
    Strings got;
    auto record = [&](const std::string& e) { got.push_back(e); };
    CHECK(SpriteAnimInstance::kMaxLoops == 4);

    // Under four passes every loop is replayed and every event fires.
    SpriteAnimInstance small;
    small.Bind(MakeAnim("st", d, AnimDirection::Forward, true, tags));
    small.Update(3.75f, record);
    CHECK(got.size() == 15);
    CHECK(small.GetCurrentFrameIndex() == 3 && near(small.GetTimer(), 0.0f));
    got.clear();

    // Four passes or more: the whole passes are dropped. 100.5 seconds lands
    // where 0.5 seconds would, and only those two events fire.
    SpriteAnimInstance big;
    big.Bind(MakeAnim("st", d, AnimDirection::Forward, true, tags));
    big.Update(100.5f, record);
    CHECK(got == (Strings{ "b", "c" }));
    CHECK(big.GetCurrentFrameIndex() == 2 && near(big.GetTimer(), 0.0f));
    CHECK(big.IsPlaying() && !big.IsFinished());
    got.clear();

    // Exactly four passes from a frame start: the same frame, no events.
    big.Update(4.0f, record);
    CHECK(got.empty());
    CHECK(big.GetCurrentFrameIndex() == 2 && near(big.GetTimer(), 0.0f));

    // The frame reached is the one small steps reach. Reverse and ping-pong too.
    const AnimDirection dirs[3] = { AnimDirection::Forward, AnimDirection::Reverse, AnimDirection::PingPong };
    for (AnimDirection dir : dirs) {
        auto data = MakeAnim("cmp", { 0.25f, 0.5f, 0.25f, 0.125f }, dir, true);
        SpriteAnimInstance stepped, jumped;
        stepped.Bind(data);
        jumped.Bind(data);
        stepped.Update(0.375f);                    // start both part way in
        jumped.Update(0.375f);
        for (int i = 0; i < 400; i++)
            stepped.Update(0.125f);                // 50 seconds in small steps
        jumped.Update(50.0f);
        CHECK(jumped.GetCurrentFrameIndex() == stepped.GetCurrentFrameIndex());
        CHECK(near(jumped.GetTimer(), stepped.GetTimer()));
        // And they stay in step afterwards (ping-pong keeps its direction).
        CHECK(StepFrames(jumped, 0.125f, 12) == StepFrames(stepped, 0.125f, 12));
    }

    // A play-once animation is not shortened: it finishes and fires its events.
    SpriteAnimInstance once;
    once.Bind(MakeAnim("once", d, AnimDirection::Forward, false, tags));
    once.Update(100.5f, record);
    CHECK(got == (Strings{ "b", "c", "d" }));
    CHECK(once.IsFinished() && once.GetCurrentFrameIndex() == 3);
    got.clear();

    // A loop override decides, not the data.
    SpriteAnimInstance forced;
    forced.Bind(MakeAnim("once", d, AnimDirection::Forward, false, tags));
    forced.SetLoopOverride(true);
    forced.Update(100.5f, record);
    CHECK(got == (Strings{ "b", "c" }));
    CHECK(forced.IsPlaying());
    got.clear();

    // Frames without a duration make a pass of no length: nothing to skip, no hang.
    SpriteAnimInstance flat;
    flat.Bind(MakeAnim("flat", { 0.0f, 0.0f }, AnimDirection::Forward, true));
    flat.Update(1000.0f);
    CHECK(flat.IsPlaying());
}

// ---------------------------------------------------------------------------
// Slice keys hold until the next key
// ---------------------------------------------------------------------------

static void TestSliceKeysHold()
{
    auto data = MakeAnim("h", { 0.25f, 0.25f, 0.25f, 0.25f, 0.25f });
    auto add = [&](const char* name, int frame, int x) {
        AnimSlice s;
        s.name = name;
        s.frameIndex = frame;
        s.x = x;
        data->slices.push_back(s);
    };
    add("box", 3, 30);                           // out of order on purpose
    add("box", 1, 10);
    add("late", 4, 40);

    CHECK(data->FindSlice("box", 0) == nullptr);             // before its first key
    CHECK(data->FindSlice("box", 1) && data->FindSlice("box", 1)->x == 10);
    CHECK(data->FindSlice("box", 2) && data->FindSlice("box", 2)->x == 10);
    CHECK(data->FindSlice("box", 3) && data->FindSlice("box", 3)->x == 30);
    CHECK(data->FindSlice("box", 4) && data->FindSlice("box", 4)->x == 30);
    CHECK(data->FindSlice("late", 3) == nullptr);
    CHECK(data->FindSlice("late", 4) != nullptr);
    CHECK(data->FindSlice("none", 4) == nullptr);

    // From JSON. "body" is keyed on sheet frames 1 and 4, "tip" on 5 only.
    SpriteAnimManager m;
    CHECK(m.LoadFromAsepriteJsonString(R"({
      "frames": [ { "filename": "0" }, { "filename": "1" }, { "filename": "2" },
                  { "filename": "3" }, { "filename": "4" }, { "filename": "5" } ],
      "meta": {
        "frameTags": [ { "name": "early", "from": 0, "to": 2 },
                       { "name": "mid",   "from": 2, "to": 3 },
                       { "name": "late",  "from": 3, "to": 5 } ],
        "slices": [
          { "name": "body", "keys": [ { "frame": 4, "bounds": { "x": 40, "y": 0, "w": 1, "h": 1 } },
                                      { "frame": 1, "bounds": { "x": 10, "y": 0, "w": 1, "h": 1 } } ] },
          { "name": "tip",  "keys": [ { "frame": 5, "bounds": { "x": 50, "y": 0, "w": 1, "h": 1 } } ] } ] } })") == 3);

    auto early = m.GetAnimationData("early");                // sheet frames 0..2
    CHECK(early->FindSlice("body", 0) == nullptr);
    CHECK(early->FindSlice("body", 1) && early->FindSlice("body", 1)->x == 10);
    CHECK(early->FindSlice("body", 2) && early->FindSlice("body", 2)->x == 10);
    CHECK(early->FindSlice("tip", 2) == nullptr);            // its first key is after the tag

    auto mid = m.GetAnimationData("mid");                    // sheet frames 2..3: no key inside
    CHECK(mid->slices.size() == 1);                          // the key of frame 1, carried in
    CHECK(mid->FindSlice("body", 0) && mid->FindSlice("body", 0)->x == 10);
    CHECK(mid->FindSlice("body", 1) && mid->FindSlice("body", 1)->x == 10);

    auto late = m.GetAnimationData("late");                  // sheet frames 3..5
    CHECK(late->FindSlice("body", 0) && late->FindSlice("body", 0)->x == 10);
    CHECK(late->FindSlice("body", 1) && late->FindSlice("body", 1)->x == 40);
    CHECK(late->FindSlice("body", 2) && late->FindSlice("body", 2)->x == 40);
    CHECK(late->FindSlice("tip", 1) == nullptr);
    CHECK(late->FindSlice("tip", 2) && late->FindSlice("tip", 2)->x == 50);

    // The instance asks for the frame it is on.
    CHECK(m.Play("late"));
    CHECK(m.FindSlice("body") && m.FindSlice("body")->x == 10);
    m.GetInstance().SeekFrame(2);
    CHECK(m.FindSlice("body") && m.FindSlice("body")->x == 40);
}

// ---------------------------------------------------------------------------
// A file whose name is outside ASCII
// ---------------------------------------------------------------------------

static void TestJsonUnicodePath(const std::string& scratch)
{
    const std::filesystem::path file =
        std::filesystem::path(scratch) / std::filesystem::path(L"h\u00E9ros_\u56FE.json");
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << R"({ "frames": [ { "filename": "a" }, { "filename": "b" } ] })";
    }
    SpriteAnimManager m;
    CHECK(m.LoadFromAsepriteJson(file) == 1);
    CHECK(m.HasAnimation("default"));

    // A missing file fails cleanly through the same overload.
    CHECK(m.LoadFromAsepriteJson(std::filesystem::path(scratch) / L"\u56FE_missing.json") == 0);
    std::error_code ec;
    std::filesystem::remove(file, ec);
}

int main(int argc, char** argv)
{
    const std::string scratch = (argc > 1) ? argv[1] : ".";

#if defined(SPRITE_ANIM_TEST_SYS_LOG)
    const std::string logPath = scratch + "/sprite_anim_test.log";
    Log::setConsoleOutputEnabled(false);
    const bool logOpen = Log::open(logPath);
    CHECK(logOpen);
#endif

    TestData();
    TestDurations();
    TestForward();
    TestReverse();
    TestPingPong();
    TestLoopOverride();
    TestTimeScale();
    TestPauseResume();
    TestSeekAndStop();
    TestEvents();
    TestCallbacksThatChangeTheInstance();
    TestBadInput();
    TestProgress();
    TestSlicesFlipsDrawState();
    TestManagerLibrary();
    TestManagerPlayback();
    TestManagerFollowup();
    TestJsonArrayForm();
    TestJsonHashForm();
    TestJsonNoTags();
    TestJsonFailures();
    TestJsonFromFile(scratch);
    TestRepeatCount();
    TestStartEvent();
    TestStallSkipsWholeLoops();
    TestSliceKeysHold();
    TestJsonUnicodePath(scratch);

#if defined(SPRITE_ANIM_TEST_SYS_LOG)
    if (logOpen)
        CheckLogFile(logPath);
#endif

    return microtest_summary();
}
