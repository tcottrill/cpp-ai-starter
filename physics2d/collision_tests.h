// SPDX-License-Identifier: MIT
//
// collision_tests.h: the original collision function names, kept so existing
// callers still build. Each one is now a thin wrapper over collision2d.h
// (namespace aae::collision), which new code should use directly: it adds
// contact normals and depths, raycasts, and works in Y-up (OpenGL) and Y-down
// (Vulkan / window) coordinates alike. See coords2d.h for converting between them.
//
// Rect2D works in either Y direction too: (x, y) is its smallest corner, and a
// negative width or height is accepted.
//
#pragma once

#include <vector>
#include "MathUtils.h"
#include "circle.h"
#include "rect2d.h"
#include "collision2d.h"

using std::vector; // preserve original API style

// Conversions from the engine's shape classes.
aae::collision::AABB   toAABB(const Rect2D& r);
aae::collision::Circle toCircle(const ::Circle& c);
Rect2D                 toRect2D(const aae::collision::AABB& box);

// CIRCLE/CIRCLE
bool circleCircle(const ::Circle& c1, const ::Circle& c2);

// RECTANGLE/RECTANGLE
bool rectRect(const Rect2D& r1, const Rect2D& r2);

// CIRCLE/RECTANGLE
bool circleRect(const ::Circle& c, const Rect2D& r);

// POLYGON (convex, either winding)
bool checkCollisionOneSided(const vector<Vec2>& object1, const vector<Vec2>& object2);
bool isColliding(const vector<Vec2>& object1, const vector<Vec2>& object2);
bool rect_to_poly_collision(const Rect2D& r, const vector<Vec2>& poly);

// Bounding box of a polygon, for a cheap first test.
Rect2D Rectangle_Test(const vector<Vec2>& poly);

// LINE helpers
// The point `distance` units past (x2, y2), continuing the line from (x1, y1).
// Returns (x2, y2) for a zero-length line.
aae::math::ivec2 calculate_line_point(int x1, int y1, int x2, int y2, int distance);
float dist(float px, float py, float x1, float y1);

// LINE / POINT / CIRCLE tests
// linePoint: the point is within `tolerance` world units of the segment.
bool linePoint(float x1, float y1, float x2, float y2, float px, float py,
    float tolerance = 0.1f);
bool pointCircle(float px, float py, float cx, float cy, float r);
bool lineCircle(float x1, float y1, float x2, float y2,
    float cx, float cy, float r);
