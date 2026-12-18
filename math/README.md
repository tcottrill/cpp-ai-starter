# math

Four small header-only math files for 2D programs, standard library only: vector and matrix types with GLM-style helpers, an axis-aligned rectangle, a circle, and sRGB colour helpers. Plain C++17. Nothing to compile.

## Files

| File | |
|---|---|
| `MathUtils.h` | Vectors (`vec2`, `vec3`, `vec4`, integer and double variants), `mat2`, `mat4` (column-major), `ortho`, `radians`, `value_ptr`, `normalize` and friends. Everything is in namespace `aae::math` |
| `rect2d.h` | `Rect2D`: position, size, half size, `contains` and related tests. Includes `MathUtils.h` and declares the global alias `using Vec2 = aae::math::vec2;` |
| `circle.h` | `Circle`: centre (`_x`, `_y`) and `radius`, area, point-in-circle. A global class with the same `Vec2` alias; the older collision names in `physics2d` take it. New collision code uses `aae::collision::Circle` from `physics2d` |
| `color_srgb.h` | `SRGB(r,g,b,a)`, `SRGBHex(0xRRGGBB, a)` and packed-colour helpers: author colours in sRGB, get the linear `vec4` a linear-light renderer wants. Includes `MathUtils.h` |
| `tests/math_tests.cpp` | The tests |
| `tests/build_and_run.bat` | Builds and runs them with MSVC |

## Integration

- Copy the headers into one folder and put it on the include path. `rect2d.h`, `circle.h` and `color_srgb.h` include `MathUtils.h`, so take that one with any of them.
- The types live in namespace `aae::math`. `Rect2D` is in the global namespace and uses the alias `Vec2` (a global `using`), so a program with its own `Vec2` will collide with it.
- `MathUtils.h` undefines the macros `min`, `max` and `clamp` while it is included (and restores `clamp` at its end if it was defined).

## Licence

All four headers are MIT (`// SPDX-License-Identifier: MIT` on their first line).

`MathUtils.h` was rewritten on 2026-12-15 to replace an older header that still carried Erin Catto's 2006-2007 notice. The rewrite keeps every name, signature and expression order, so programs need no change and get the same results to the bit: a test program that calls every function over a spread of inputs printed byte-identical output against the old and new header (MSVC `/Od` and `/O2`, g++ `-O0` and `-O2`). One difference: the MSVC `#pragma warning` lines are now inside `#ifdef _MSC_VER`, so g++ `-Wall` no longer reports unknown pragmas.

## Tests

`tests\build_and_run.bat [c++17|c++20]` (MSVC). Linux, from this folder:

```
g++ -std=c++17 -Wall -Wextra -I. tests/math_tests.cpp -o /tmp/t && /tmp/t
```

Each run ends with `N checks, 0 failures`. Covered: `Rect2D(10,20,30,40).contains` at an inside point, the edges and outside points; `SRGBHex(0x808080)` red channel within 1e-4 of 0.21586; `ortho(0,1920,1080,0,-1,1)` mapping (0,0) to (-1,1) and (1920,1080) to (1,-1).

## Rules and traps

- A program that vendors these files keeps them byte-identical to this master. Change the master first.
- `MathUtils.h`, `rect2d.h` and `color_srgb.h` use LF line endings; a program's git should store them verbatim (`-text` in `.gitattributes`).
