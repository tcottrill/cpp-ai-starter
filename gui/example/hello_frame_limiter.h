// SPDX-License-Identifier: MIT
// hello_frame_limiter.h - a small frame limiter for the example's Vulkan loop.
//
// Why a host needs one. With the low-latency present policy (MAILBOX, or
// IMMEDIATE) the present call never blocks, so a loop that draws and presents
// would run thousands of frames a second and burn a core and the GPU for
// nothing. With the default policy (FIFO) the display paces the loop, but
// finished frames wait in a queue and what is on screen is several refreshes
// behind the mouse, which is what makes a dragged slider lag. The host asks for
// the low-latency mode and paces the loop itself, only while vk_core says the
// mode needs it (VK_NeedsFrameLimiter, asked every frame): running a limiter on
// top of a blocking FIFO present would put two pacers on two clocks.
//
// The gui module does not pace frames; every host writes its own. This one is
// portable C++ (<chrono> and <thread> only) and is shared by the Windows and
// Linux builds.
//
// Use: SetRate(hz) when the rate is known or changes, Throttle() once at the
// end of each presented frame while a limiter is wanted, Reset() when it is
// not (so a later Throttle() does not try to catch up on the time off).
#pragma once

#include <chrono>
#include <thread>

class HelloFrameLimiter
{
public:
    static constexpr double kMinHz = 30.0;
    static constexpr double kMaxHz = 480.0;
    static constexpr double kDefaultHz = 60.0;

    // The rate a limiter runs at for a display refresh rate: the refresh rate,
    // 60 when it is unknown (zero, negative or not a number), never below 30 or
    // above 480.
    static double RateForRefresh(double refreshHz)
    {
        if (!(refreshHz > 0.0))
            return kDefaultHz;
        if (refreshHz < kMinHz) return kMinHz;
        if (refreshHz > kMaxHz) return kMaxHz;
        return refreshHz;
    }

    // Sets the target rate (clamped as RateForRefresh does). The deadline
    // already scheduled is kept, so a small change does not cause a hitch.
    void SetRate(double hz)
    {
        rateHz_ = RateForRefresh(hz);
        period_ = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / rateHz_));
    }

    double Rate() const { return rateHz_; }

    // Forget the schedule: the next Throttle() starts a new one and does not sleep.
    void Reset() { armed_ = false; }

    // Call once at the end of a frame. Sleeps until the frame's deadline (one
    // period after the previous deadline), most of it with the thread asleep.
    // A frame that ran long is not made up for by running the next ones fast
    // beyond one period: once more than one period late, the schedule starts
    // again from now.
    void Throttle()
    {
        const Clock::time_point now = Clock::now();
        if (!armed_)
        {
            armed_ = true;
            next_ = now + period_;   // the first frame after a Reset is not delayed
            return;
        }
        next_ += period_;
        if (now > next_ + period_)
        {
            next_ = now;             // far behind: do not run a burst of fast frames to catch up
            return;
        }
        if (now >= next_)
            return;

        // Sleep for all but the last millisecond (a sleep can return late), then
        // give the CPU away in a short loop for the rest. The loop is at most a
        // millisecond a frame, not a spin on the whole frame.
        constexpr std::chrono::microseconds kSpinSlack(1000);
        if (next_ - now > kSpinSlack)
            std::this_thread::sleep_for(next_ - now - kSpinSlack);
        while (Clock::now() < next_)
            std::this_thread::yield();
    }

private:
    using Clock = std::chrono::steady_clock;
    double rateHz_ = kDefaultHz;
    Clock::duration period_ = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / kDefaultHz));
    Clock::time_point next_{};
    bool armed_ = false;
};
