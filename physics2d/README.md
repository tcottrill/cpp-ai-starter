# physics2d

2D collision tests for games, plus the deterministic maths they are built on. Plain C++17, standard library only, on `aae::math::vec2` from the `math` module. No broad phase and no physics response: it answers "do these touch, how do I push them apart, where does this ray or moving shape hit". MIT.

## Files

| File | |
|---|---|
| `collision2d.h`, `collision2d.cpp` | Shapes and tests, namespace `aae::collision` |
| `coords2d.h` | Header-only helpers for moving points and shapes between Y-up (OpenGL) and Y-down (Vulkan, window) spaces, and between pixels and NDC |
| `det.h`, `det.cpp` | Deterministic `sin`, `cos`, `sincos`, `atan2`, a PCG32 `Random` and an FNV-1a `Hash`, namespace `aae::physics::det` |
| `fp_strict.h` | Stops the build under fast maths, `/fp:contract` or x87 float maths. Included by `collision2d.h` and `det.h` |
| `collision_tests.h`, `collision_tests.cpp` | The older function names (`circleCircle`, `rectRect`, `isColliding`, ...) as thin wrappers, for programs written against them. New code uses `collision2d.h` |
| `tests\` | Four test programs, the guard probe, and the Windows and Linux scripts |

## Entry points

Shapes: `AABB` (smallest and largest corner), `Circle`, `Segment`, `Capsule`, `ConvexPolygon` (a view of points, not a copy), `OrientedBox` (from `makeOrientedBox(center, halfSize, angle)`, converts to `ConvexPolygon`), `Ray` (origin, unit direction, maximum distance).

- `overlaps(a, b)`: yes or no, for every pair of shapes.
- `contains(shape, point)`, `onSegment(segment, point, tolerance)`.
- `collide(a, b, Contact&)`: yes or no plus `Contact{normal, depth, point}`.
- `raycast(ray, shape, RayHit&)`: first hit, `RayHit{distance, point, normal}`.
- `cast(mover, translation, target, CastHit&)`: first touch of a moving circle or capsule, `CastHit{t, point, normal}` with `t` in 0..1.
- Helpers: `closestPoint`, `closestPointOnEdge`, `distance`, `boundsOf`, `corners`, `convexHull`, `cross`.
- `coords2d.h`: `YAxis::Up` / `YAxis::Down`, `flipY`, `convert`, `rectFromTopLeft`, `rectFromBottomLeft`, `topLeft`, `bottomLeft`, `windowToNdcGL`, `windowToNdcVulkan`, `ndcGLToWindow`, `ndcVulkanToWindow`, `windowToWorld`.
- `det.h`: `det::sin`, `det::cos`, `det::sincos`, `det::atan2`, `det::Random` (`next`, `below`, `nextFloat`, `range`, `state`, `setState`), `det::Hash` (`add`, `value`).

Each header starts with a comment that is the reference.

```cpp
#include "collision2d.h"
using namespace aae::collision;

Circle ball(100.0f, 50.0f, 8.0f);
AABB   wall = AABB::fromCornerSize({ 104.0f, 0.0f }, { 20.0f, 200.0f });
Contact c;
if (collide(ball, wall, c))
    ball.center = ball.center - c.normal * c.depth;   // move A out of B
```

## Integration

- Copy the folder's eight source files and compile `collision2d.cpp` and `det.cpp`. Add `collision_tests.cpp` only if the program uses the older names.
- Put the `math` module on the include path: the files include `MathUtils.h` by its bare name. The older names also need `rect2d.h` and `circle.h` from `math`.
- Build with strict floating point: MSVC `/fp:precise` (the default), GCC and Clang `-ffp-contract=off` and no `-ffast-math`. `fp_strict.h` refuses the builds it can detect; it cannot detect a missing `-ffp-contract=off`, so that flag is required.
- No link library, no other module.

## Determinism rules

These hold for this module and for any game code whose results affect play (movement, bullet patterns, AI, spawning). Follow them and a replay (the inputs of each fixed step plus the random seed) plays back the same on every build.

1. 32-bit floats in IEEE mode only: x64 and ARM64, no 32-bit x86 (its x87 maths rounds differently), no `long double` in play code.
2. No fast maths and no fused multiply-add: the flags under Integration. GCC in its default `gnu++` mode fuses whenever the CPU target has FMA (`-march=native`, `-mfma`, ARM64), and that changes results, so `-ffp-contract=off` is required there.
3. No C library trig or exponentials (`std::sin`, `cos`, `atan2`, `exp`, `pow`): they differ between runtimes. Use `det::sin`, `det::cos`, `det::sincos`, `det::atan2`. `std::sqrt` is fine (IEEE rounds it exactly). For damping and drag use `v *= 1 / (1 + h * c)`, not `exp`.
4. A fixed order everywhere: no iterating over hash containers, sorts with no ties, objects processed in id order.
5. Random numbers from `det::Random`, seeded by the game and saved in the replay. Never `std::rand` or `MathUtils.h`'s `random()` for anything that affects play.
6. A fixed time step for everything that affects play.
7. Check it: hash the play state with `det::Hash` (positions, velocities) and compare the hash between builds, as `tests\test_determinism.cpp` does.

`det::sin` and `det::cos` are accurate to about 2e-6 for |x| <= 2 pi and 1e-4 for |x| <= 1e4, and return NaN beyond +-1e6 radians: wrap angles that grow. `det::Hash` hashes bit patterns, so +0.0 and -0.0 hash differently.

## Tests

`tests\build_and_run.bat [test_name]` (MSVC, `/W4 /WX`): builds and runs `test_collision2d`, `test_compat`, `test_det` and `test_determinism` twice, plain x64 and `/arch:AVX2`, then checks that `det.cpp`, `collision2d.cpp` and a file that only includes `collision2d.h` are refused with `/fp:fast` and `/fp:contract`.

Linux: `sh tests/build_and_run_linux.sh [test_name]` (g++, or `CXX=clang++`; `-Wall -Wextra -Werror`). On a CPU with FMA it runs the tests again with `-mfma`, checks that a build allowed to fuse multiply-add fails `test_det`, and checks that `-ffast-math` and `-mfpmath=387` builds are refused.

`test_determinism` is the whole-scene check: 1,000 circles bounce in a box for 600 steps with contacts, raycasts and `det` maths, every step goes into one hash, and the final hash is stored in the test and must be the same on every build. Build it with `-DDET_TRACE` to print the hash after each step and find where two builds part ways.

Both scripts expect the `math` folder beside this one. Each test program ends with `N passed, 0 failed`.

## Rules and traps

- Nothing here knows which way Y points. All the shapes in one test must be in the same space; convert with `coords2d.h` when they are not (a Y-down mouse position against Y-up world objects).
- `Contact::normal` is a unit vector from shape A toward shape B. Move B by `normal * depth`, or A by `-normal * depth`.
- Polygons must be convex with 3 or more points, either winding. Every test returns false for fewer points; use `Segment` for a line.
- `ConvexPolygon` does not own its points. Keep the array or vector alive while the polygon is used.
- `Ray` normalizes its direction in the constructor; a zero direction stays zero.
- There are two `Circle` types: `aae::collision::Circle` here and the global `Circle` class in `math\circle.h`, which only the older names use. `toCircle`, `toAABB` and `toRect2D` in `collision_tests.h` convert.
- `collision_tests.h` has `using std::vector;` at global scope, kept for the older callers.
- The same inputs give the same bits on MSVC, GCC and Clang, x64 and ARM64, only with the strict floating-point flags above. Use `det::` trig and `det::Random`, never `std::rand` or the C library's `sin` and `cos`, for anything a replay depends on.
- A program that vendors these files keeps them byte-identical to this master. Change the master first and run the tests.
