# frame_limiter

Paces a loop to a frame rate when nothing else does. One small class, `FrameLimiter`: C++17, standard library only (plus `winmm` on Windows, linked by a pragma). MIT.

## Files

| File | |
|---|---|
| `frame_limiter.h`, `frame_limiter.cpp` | `FrameLimiter` |
| `tests\` | The test program and its Windows script |

## When a program needs one

- A present that waits for the display already paces the loop: OpenGL with a swap interval, Vulkan FIFO. Run no limiter on top of it.
- A present that never waits lets the loop run thousands of frames a second: OpenGL with swap interval 0, Vulkan MAILBOX or IMMEDIATE. Throttle then.
- With `vk_core`, ask `VK_NeedsFrameLimiter(ctx)` every frame; the answer can change when the swapchain is recreated.
- An emulator uses it to hold the emulated machine's own rate (`SetRate(59.94)`).

## Entry points

- `SetRate(hz)`: the target rate, 1 to 1000 frames per second; anything that is not a positive number gives 60. `Rate()`, `Period()`.
- `FrameLimiter::RateForRefresh(displayHz)`: a display's refresh rate as a limiter rate: the rate itself, 60 when unknown, never below 30 or above 480.
- `Throttle()`: call once at the end of each frame; waits until the frame's deadline.
- `Reset()`: forget the schedule; the next `Throttle` does not wait.
- `FrameLimiter::Advance(schedule, now, period)`: the schedule without the waiting, for tests and for a program with its own wait.

```cpp
#include "frame_limiter.h"

FrameLimiter limiter;
limiter.SetRate(FrameLimiter::RateForRefresh(displayHz));

while (window.PumpEvents()) {
    RunFrame();                                   // update, draw, present
    if (VK_NeedsFrameLimiter(ctx)) limiter.Throttle();
    else                           limiter.Reset();
}
```

## Integration

Copy the two files and compile `frame_limiter.cpp`. No include path beyond its own folder, no other module. On Windows it links `winmm` by itself.

## Tests

`tests\build_and_run.bat [c++17|c++20]` (MSVC, `/W4 /WX`). Linux, from this folder:

```
g++ -std=c++17 -Wall -Wextra -pthread -I. tests/frame_limiter_tests.cpp frame_limiter.cpp -o /tmp/t && /tmp/t
```

The schedule is tested exactly, with made-up times and no waiting. One part runs real frames against the clock (20 frames at 100 per second must take 190 ms or more); its upper bounds are wide, so it also passes on a busy machine. The run ends with `N checks, 0 failures`.

## Rules and traps

- Deadlines are one period apart on a fixed grid, so the average rate is exact and a frame that is a little late does not shift the ones after it.
- A frame more than one period late is not made up for: the schedule starts again from that moment, with no burst of fast frames.
- The first `Throttle` after construction or `Reset` does not wait.
- Call `Reset()` on frames where the limiter is not wanted. Without it, the first `Throttle` after a long gap is simply the "more than one period late" case, which is harmless but skips one wait.
- `Throttle` sleeps for all but the last millisecond and yields in a short loop for the rest. That last millisecond uses CPU on purpose: no OS sleep is dependable at that size.
- Windows: while at least one `FrameLimiter` exists the process asks for a 1 ms system timer tick (`timeBeginPeriod(1)`) and gives it back when the last one is destroyed. Without it a sleep returns on a tick of about 15 ms.
- One limiter per loop, used from one thread. The count of live limiters is not thread-safe either: create and destroy them on one thread.
- The `gui` example has its own small copy (`hello_frame_limiter.h`) from before this module existed. On its very first frame it waits one period longer than this one does.
- A program that vendors these files keeps them byte-identical to this master. Change the master first and run the tests.
