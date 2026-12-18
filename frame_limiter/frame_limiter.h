// SPDX-License-Identifier: MIT
// frame_limiter.h: paces a loop to a frame rate when nothing else does.
//
// When a program needs one. A present that waits for the display (OpenGL with
// a swap interval, Vulkan FIFO) already paces the loop: run no limiter on top
// of it, or two pacers fight on two clocks. A present that never waits (swap
// interval 0, Vulkan MAILBOX or IMMEDIATE) lets the loop run thousands of
// frames a second for nothing: that is when to throttle. With vk_core, ask
// VK_NeedsFrameLimiter(ctx) every frame. An emulator also uses it to hold the
// emulated machine's own rate.
//
//   FrameLimiter limiter;
//   limiter.SetRate(FrameLimiter::RateForRefresh(displayHz));   // or SetRate(59.94)
//   while (running) {
//       RunFrame();                       // update, draw, present
//       if (needLimiter) limiter.Throttle();
//       else             limiter.Reset(); // so a later Throttle does not catch up
//   }
//
// How it waits. Throttle sleeps until the frame's deadline, one period after
// the previous deadline, so the average rate is exact and a late frame does
// not shift the ones after it. It sleeps for all but the last millisecond and
// yields the CPU in a short loop for the rest, because no OS sleep is
// dependable to the millisecond. A frame more than one period late is not
// made up for: the schedule starts again from now, with no burst of fast
// frames.
//
// Windows. A sleep there returns on the system timer's tick, about 15 ms by
// default, which is useless at frame granularity. While at least one
// FrameLimiter exists the process asks for a 1 ms tick (timeBeginPeriod) and
// gives it back when the last one is destroyed. Other systems need nothing.
//
// One limiter per loop; not thread-safe; any number per process. Plain C++17,
// standard library only (plus winmm on Windows, linked by a pragma).

#pragma once

#include <chrono>

class FrameLimiter
{
public:
    using Clock = std::chrono::steady_clock;

    static constexpr double kMinHz = 1.0;
    static constexpr double kMaxHz = 1000.0;
    static constexpr double kDefaultHz = 60.0;

    FrameLimiter();
    ~FrameLimiter();
    FrameLimiter(const FrameLimiter&) = delete;
    FrameLimiter& operator=(const FrameLimiter&) = delete;

    // The rate to run at for a display's refresh rate: the refresh rate itself,
    // 60 when it is unknown (zero, negative or not a number), and never below
    // 30 or above 480.
    static double RateForRefresh(double refreshHz);

    // Sets the target rate in frames per second, clamped to kMinHz..kMaxHz; a
    // value that is not a positive number gives kDefaultHz. The deadline
    // already scheduled is kept, so a small change does not cause a hitch.
    void SetRate(double hz);
    double Rate() const { return rateHz_; }
    Clock::duration Period() const { return period_; }

    // Forget the schedule: the next Throttle starts a new one and does not wait.
    void Reset() { schedule_.armed = false; }

    // Call once at the end of each frame. Waits until the frame's deadline.
    void Throttle();

    // ---- the schedule, without the waiting (Throttle uses it; tests drive it) ----

    struct Schedule {
        Clock::time_point next{};
        bool armed = false;
    };

    // Moves the schedule on by one frame and returns the time to wait until.
    // A result at or before `now` means do not wait. The first call after a
    // Reset does not wait; a call more than one period late restarts the
    // schedule from `now`.
    static Clock::time_point Advance(Schedule& schedule, Clock::time_point now, Clock::duration period);

private:
    double          rateHz_ = kDefaultHz;
    Clock::duration period_{};
    Schedule        schedule_;
};
