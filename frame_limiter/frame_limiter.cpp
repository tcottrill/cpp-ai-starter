// SPDX-License-Identifier: MIT
// frame_limiter.cpp: see frame_limiter.h.

#include "frame_limiter.h"

#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>
#pragma comment(lib, "winmm.lib")
#endif

namespace {

// How many limiters are alive: the 1 ms timer tick is held while it is above 0.
int g_limiters = 0;

void TimerTickAcquire()
{
    if (g_limiters++ == 0) {
#ifdef _WIN32
        timeBeginPeriod(1);
#endif
    }
}

void TimerTickRelease()
{
    if (--g_limiters == 0) {
#ifdef _WIN32
        timeEndPeriod(1);
#endif
    }
}

FrameLimiter::Clock::duration PeriodFor(double hz)
{
    return std::chrono::duration_cast<FrameLimiter::Clock::duration>(std::chrono::duration<double>(1.0 / hz));
}

} // namespace

FrameLimiter::FrameLimiter()
    : period_(PeriodFor(kDefaultHz))
{
    TimerTickAcquire();
}

FrameLimiter::~FrameLimiter()
{
    TimerTickRelease();
}

double FrameLimiter::RateForRefresh(double refreshHz)
{
    if (!(refreshHz > 0.0))
        return kDefaultHz;
    if (refreshHz < 30.0) return 30.0;
    if (refreshHz > 480.0) return 480.0;
    return refreshHz;
}

void FrameLimiter::SetRate(double hz)
{
    if (!(hz > 0.0))
        hz = kDefaultHz;
    if (hz < kMinHz) hz = kMinHz;
    if (hz > kMaxHz) hz = kMaxHz;
    rateHz_ = hz;
    period_ = PeriodFor(hz);
}

FrameLimiter::Clock::time_point FrameLimiter::Advance(Schedule& schedule, Clock::time_point now,
                                                      Clock::duration period)
{
    if (!schedule.armed) {
        schedule.armed = true;
        schedule.next = now;             // this frame's deadline is now: it is not delayed
        return now;
    }
    schedule.next += period;
    if (now > schedule.next + period) {
        schedule.next = now;             // far behind: no burst of fast frames to catch up
        return now;
    }
    return schedule.next;
}

void FrameLimiter::Throttle()
{
    const Clock::time_point now = Clock::now();
    const Clock::time_point until = Advance(schedule_, now, period_);
    if (until <= now)
        return;

    // Sleep for all but the last millisecond (a sleep can return late), then
    // give the CPU away in a short loop for the rest.
    const std::chrono::microseconds slack(1000);
    if (until - now > slack)
        std::this_thread::sleep_for(until - now - slack);
    while (Clock::now() < until)
        std::this_thread::yield();
}
