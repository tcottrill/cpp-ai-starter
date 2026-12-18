// SPDX-License-Identifier: MIT
// collision_tests.cpp: the original API as wrappers over collision2d.cpp.

#include "collision_tests.h"

#include <cmath>

namespace col = aae::collision;

col::AABB toAABB(const Rect2D& r)
{
    return col::AABB::fromCornerSize(Vec2(r.x, r.y), Vec2(r.width, r.height));
}

col::Circle toCircle(const ::Circle& c)
{
    return col::Circle(c._x, c._y, c.radius);
}

Rect2D toRect2D(const col::AABB& box)
{
    return Rect2D(box.min, box.size());
}

bool circleCircle(const ::Circle& c1, const ::Circle& c2)
{
    return col::overlaps(toCircle(c1), toCircle(c2));
}

bool rectRect(const Rect2D& r1, const Rect2D& r2)
{
    return col::overlaps(toAABB(r1), toAABB(r2));
}

bool circleRect(const ::Circle& c, const Rect2D& r)
{
    return col::overlaps(toCircle(c), toAABB(r));
}

bool checkCollisionOneSided(const vector<Vec2>& object1, const vector<Vec2>& object2)
{
    // Only half of a separating-axis test; kept for old callers. isColliding is the full test.
    const col::ConvexPolygon a(object1), b(object2);
    for (std::size_t i = 0; i < a.count; ++i) {
        const Vec2 axis = aae::math::perp(a[(i + 1) % a.count] - a[i]);
        float minA = INFINITY, maxA = -INFINITY, minB = INFINITY, maxB = -INFINITY;
        for (std::size_t k = 0; k < a.count; ++k) {
            const float d = aae::math::dot(axis, a[k]);
            minA = std::fmin(minA, d);
            maxA = std::fmax(maxA, d);
        }
        for (std::size_t k = 0; k < b.count; ++k) {
            const float d = aae::math::dot(axis, b[k]);
            minB = std::fmin(minB, d);
            maxB = std::fmax(maxB, d);
        }
        if (minB > maxA || minA > maxB)
            return false;
    }
    return true;
}

bool isColliding(const vector<Vec2>& object1, const vector<Vec2>& object2)
{
    return col::overlaps(col::ConvexPolygon(object1), col::ConvexPolygon(object2));
}

bool rect_to_poly_collision(const Rect2D& r, const vector<Vec2>& poly)
{
    return col::overlaps(toAABB(r), col::ConvexPolygon(poly));
}

Rect2D Rectangle_Test(const vector<Vec2>& poly)
{
    return toRect2D(col::boundsOf(col::ConvexPolygon(poly)));
}

aae::math::ivec2 calculate_line_point(int x1, int y1, int x2, int y2, int distance)
{
    const Vec2 dir = aae::math::normalize(Vec2(x2 - x1, y2 - y1));
    return aae::math::ivec2(static_cast<int>(std::lround(x2 + dir.x * distance)),
                            static_cast<int>(std::lround(y2 + dir.y * distance)));
}

float dist(float px, float py, float x1, float y1)
{
    return std::hypot(px - x1, py - y1);
}

bool linePoint(float x1, float y1, float x2, float y2, float px, float py, float tolerance)
{
    return col::onSegment(col::Segment(x1, y1, x2, y2), Vec2(px, py), tolerance);
}

bool pointCircle(float px, float py, float cx, float cy, float r)
{
    return col::contains(col::Circle(cx, cy, r), Vec2(px, py));
}

bool lineCircle(float x1, float y1, float x2, float y2, float cx, float cy, float r)
{
    return col::overlaps(col::Segment(x1, y1, x2, y2), col::Circle(cx, cy, r));
}
