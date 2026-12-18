// SPDX-License-Identifier: MIT
// Tests for frame_limiter. The schedule is tested exactly, with made-up times
// and no waiting. One part runs real frames against the clock; its bounds are
// wide, because a busy or virtual machine wakes late.
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <thread>

#include "frame_limiter.h"

static int g_tests = 0, g_fails = 0;
#define CHECK(...) do { \
    g_tests++; \
    if (!(__VA_ARGS__)) { g_fails++; std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #__VA_ARGS__); } \
} while (0)

using Clock = FrameLimiter::Clock;
using std::chrono::milliseconds;

static Clock::time_point At(int ms) { return Clock::time_point(milliseconds(ms)); }

static void Rates()
{
    CHECK(FrameLimiter::RateForRefresh(60.0) == 60.0);
    CHECK(FrameLimiter::RateForRefresh(143.98) == 143.98);
    CHECK(FrameLimiter::RateForRefresh(0.0) == 60.0);          // unknown
    CHECK(FrameLimiter::RateForRefresh(-75.0) == 60.0);
    CHECK(FrameLimiter::RateForRefresh(std::nan("")) == 60.0);
    CHECK(FrameLimiter::RateForRefresh(24.0) == 30.0);
    CHECK(FrameLimiter::RateForRefresh(1000.0) == 480.0);

    FrameLimiter limiter;
    CHECK(limiter.Rate() == 60.0);
    CHECK(limiter.Period() == std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(1.0 / 60.0)));
    limiter.SetRate(50.0);
    CHECK(limiter.Rate() == 50.0);
    CHECK(limiter.Period() == milliseconds(20));
    limiter.SetRate(59.94);                                    // not clamped to a display range
    CHECK(limiter.Rate() == 59.94);
    limiter.SetRate(0.0);
    CHECK(limiter.Rate() == 60.0);
    limiter.SetRate(std::numeric_limits<double>::infinity());
    CHECK(limiter.Rate() == 1000.0);
    limiter.SetRate(0.25);
    CHECK(limiter.Rate() == 1.0);
    limiter.SetRate(std::nan(""));
    CHECK(limiter.Rate() == 60.0);
}

static void ScheduleSteps()
{
    const Clock::duration period = milliseconds(10);
    FrameLimiter::Schedule s;

    // The first frame is not delayed, and sets the first deadline.
    CHECK(FrameLimiter::Advance(s, At(1000), period) == At(1000));
    CHECK(s.armed && s.next == At(1000));

    // Frames that finish early wait for a deadline one period after the last.
    CHECK(FrameLimiter::Advance(s, At(1003), period) == At(1010));
    CHECK(FrameLimiter::Advance(s, At(1012), period) == At(1020));
    CHECK(s.next == At(1020));

    // A frame a little late does not wait, and does not move the schedule:
    // the next deadline is still on the original grid.
    CHECK(FrameLimiter::Advance(s, At(1035), period) <= At(1035));
    CHECK(s.next == At(1030));
    CHECK(FrameLimiter::Advance(s, At(1036), period) == At(1040));

    // Exactly one period late is still "a little late".
    CHECK(FrameLimiter::Advance(s, At(1060), period) <= At(1060));
    CHECK(s.next == At(1050));

    // More than one period late: the schedule starts again from now, so the
    // frames after it are a full period apart (no burst to catch up).
    CHECK(FrameLimiter::Advance(s, At(1500), period) == At(1500));
    CHECK(s.next == At(1500));
    CHECK(FrameLimiter::Advance(s, At(1501), period) == At(1510));

    // After a Reset the next frame is again not delayed.
    s.armed = false;
    CHECK(FrameLimiter::Advance(s, At(9000), period) == At(9000));
    CHECK(s.next == At(9000));
    CHECK(FrameLimiter::Advance(s, At(9001), period) == At(9010));

    // Over many early frames the deadlines never drift off the grid.
    FrameLimiter::Schedule grid;
    FrameLimiter::Advance(grid, At(0), period);
    Clock::time_point last{};
    for (int i = 1; i <= 1000; i++)
        last = FrameLimiter::Advance(grid, At(i * 10 - 9), period);
    CHECK(last == At(10000));
}

static void RealFrames()
{
    // 20 frames at 100 per second: the first does not wait, the other 19 take
    // 10 ms each. Never faster than that; the upper bound is loose.
    FrameLimiter limiter;
    limiter.SetRate(100.0);
    const Clock::time_point start = Clock::now();
    for (int i = 0; i < 20; i++)
        limiter.Throttle();
    const double ms = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    std::printf("20 frames at 100 Hz took %.1f ms (190 expected)\n", ms);
    CHECK(ms >= 189.0);
    CHECK(ms < 600.0);

    // A stall is not made up for: after it, frames are still 10 ms apart.
    std::this_thread::sleep_for(milliseconds(80));
    limiter.Throttle();                                        // the late frame: no wait
    const Clock::time_point after = Clock::now();
    for (int i = 0; i < 5; i++)
        limiter.Throttle();
    const double five = std::chrono::duration<double, std::milli>(Clock::now() - after).count();
    CHECK(five >= 49.0);

    // Reset: the next Throttle returns at once.
    limiter.Reset();
    const Clock::time_point before = Clock::now();
    limiter.Throttle();
    CHECK(std::chrono::duration<double, std::milli>(Clock::now() - before).count() < 5.0);

    // Several limiters can exist and go away in any order.
    {
        FrameLimiter a;
        FrameLimiter* b = new FrameLimiter();
        a.SetRate(200.0);
        a.Throttle();
        delete b;
        a.Throttle();
    }
    limiter.Throttle();
}

int main()
{
    Rates();
    ScheduleSteps();
    RealFrames();
    std::printf("\n%d checks, %d failures\n", g_tests, g_fails);
    return g_fails ? 1 : 0;
}
