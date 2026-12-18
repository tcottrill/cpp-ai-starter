// SPDX-License-Identifier: MIT
// Not a test program: the build scripts compile this file with forbidden
// flags (fast maths, x87 maths, contraction) and require the compile to fail.
// It includes only collision2d.h, the way a game file might.
#include "../collision2d.h"

aae::collision::vec2 guardProbeCenter(const aae::collision::AABB& box) { return box.center(); }
