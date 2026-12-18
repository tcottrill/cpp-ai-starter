// SPDX-License-Identifier: MIT
// Tests for collision_tests.h (the old function names over the engine's Circle
// and Rect2D) and the MathUtils.h templates they rely on.

#include "../collision_tests.h"
#include "microtest.h"

#include <cmath>
#include <vector>

namespace tests {

static void testOldApi()
{
    CHECK(circleCircle(::Circle(0, 0, 5), ::Circle(8, 0, 4)));
    CHECK(!circleCircle(::Circle(0, 0, 5), ::Circle(20, 0, 4)));
    CHECK(rectRect(Rect2D(0, 0, 10, 10), Rect2D(5, 5, 10, 10)));
    CHECK(!rectRect(Rect2D(0, 0, 10, 10), Rect2D(11, 0, 10, 10)));
    CHECK(rectRect(Rect2D(0, 10, 10, -10), Rect2D(5, 5, 10, 10))); // negative height (Y-down placement)
    CHECK(circleRect(::Circle(12, 5, 3), Rect2D(0, 0, 10, 10)));

    const std::vector<Vec2> tri = { Vec2(0, 0), Vec2(10, 0), Vec2(5, 10) };
    const std::vector<Vec2> sq = { Vec2(4, 4), Vec2(14, 4), Vec2(14, 14), Vec2(4, 14) };
    CHECK(isColliding(tri, sq));
    CHECK(checkCollisionOneSided(tri, sq));
    CHECK(rect_to_poly_collision(Rect2D(8, 8, 1, 1), sq));

    const Rect2D r = Rectangle_Test(tri);
    CHECK(near(r.x, 0) && near(r.y, 0) && near(r.width, 10) && near(r.height, 10));

    const aae::math::ivec2 p = calculate_line_point(0, 0, 10, 0, 5);
    CHECK(p.x == 15 && p.y == 0);

    CHECK(linePoint(0, 0, 10, 0, 5, 0.05f));
    CHECK(!linePoint(0, 0, 10, 0, 5, 1.0f));
    CHECK(pointCircle(1, 1, 0, 0, 2));
    CHECK(lineCircle(-10, 0, 10, 0, 0, 3, 3));
    CHECK(near(dist(0, 0, 3, 4), 5.0f));
}

// Instantiates MathUtils.h templates, so a warning in any of them fails this
// /W4 /WX build (the header only switches off C4201, around tvec4).
static void testMathUtils()
{
    using namespace aae::math;
    CHECK(lerp(0, 10, 0.5f) == 5);
    CHECK(near(static_cast<float>(lerp(0.0, 10.0, 0.25f)), 2.5f));
    CHECK(near(lerp(vec2(0, 0), vec2(10, 20), 0.5f), vec2(5, 10)));
    CHECK(mix(2, 4, 0.5f) == 3);
    CHECK(min(3, 4) == 3 && max(3.0, 4.0) == 4.0 && clamp(5, 0, 3) == 3);

    vec4 c(0.1f, 0.2f, 0.3f, 1.0f);
    c.r = 0.5f;
    CHECK(near(c.x, 0.5f) && near(c.a, 1.0f));
    const vec4i ci(c * 10.0f);
    CHECK(ci.r == 5 && ci.g == 2 && ci.b == 3 && ci.a == 10);
    const vec4d cd(ci);
    CHECK(cd.w == 10.0 && dot(cd, cd) > 0.0);
    CHECK(near(length(normalize(c)), 1.0f));
    CHECK((ci + ci) / 2 == ci && min(ci, vec4i(0)) == vec4i(0));
    CHECK(std::fabs(length(normalize(vec4d(1.0, 2.0, 3.0, 4.0))) - 1.0) < 1e-12);
    CHECK(near(value_ptr(c)[1], 0.2f));
}

} // namespace tests

int main()
{
    tests::testOldApi();
    tests::testMathUtils();
    return microtest_summary();
}
