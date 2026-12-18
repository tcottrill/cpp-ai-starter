// SPDX-License-Identifier: MIT
// coords2d.h: moving 2D points and shapes between Y-up and Y-down spaces.
//
// The two conventions:
//   YAxis::Up    OpenGL style. Origin at the bottom-left, Y grows upward.
//                OpenGL NDC (-1..1, +1 at the top) and glReadPixels /
//                glViewport window coordinates work this way.
//   YAxis::Down  Vulkan / window style. Origin at the top-left, Y grows
//                downward. Vulkan NDC (+1 at the bottom), Win32 / SDL / GLFW
//                mouse positions, and most 2D image and tile data work this way.
//
// The tests in collision2d.h do not care which one a game uses, as long as all
// the shapes in one test are in the same space. Use these helpers when the
// shapes come from different places, such as a Y-down mouse position tested
// against Y-up world objects.
//
// A projection note: an orthographic matrix built for OpenGL, such as
// math::ortho(0, w, 0, h), draws a Y-up world upright in OpenGL but upside
// down in Vulkan, because Vulkan NDC points Y the other way. Either use
// math::ortho(0, w, h, 0) for Vulkan, or give vkCmdSetViewport a negative
// height (core since Vulkan 1.1). The collision code is unaffected either way.

#pragma once

#include <vector>

#include "collision2d.h"

namespace aae {
namespace collision {

enum class YAxis { Up, Down };

// ----------------------------------------------------------------------------
// Mirror between Y-up and Y-down inside a space spaceHeight units tall.
// Applying it twice gives back the original.
// ----------------------------------------------------------------------------

inline float flipY(float y, float spaceHeight) { return spaceHeight - y; }
inline vec2 flipY(const vec2& p, float spaceHeight) { return vec2(p.x, spaceHeight - p.y); }
inline AABB flipY(const AABB& b, float spaceHeight)
{
    return AABB(flipY(b.min, spaceHeight), flipY(b.max, spaceHeight)); // re-sorted by AABB
}
inline Circle flipY(const Circle& c, float spaceHeight)
{
    return Circle(flipY(c.center, spaceHeight), c.radius);
}
inline Segment flipY(const Segment& s, float spaceHeight)
{
    return Segment(flipY(s.a, spaceHeight), flipY(s.b, spaceHeight));
}
inline Ray flipY(const Ray& r, float spaceHeight)
{
    return Ray(flipY(r.origin, spaceHeight), vec2(r.direction.x, -r.direction.y), r.maxDistance);
}
inline void flipYInPlace(std::vector<vec2>& points, float spaceHeight)
{
    for (vec2& p : points)
        p.y = spaceHeight - p.y;
}
// A normal or other direction: mirrored, with no height involved.
inline vec2 flipDirectionY(const vec2& d) { return vec2(d.x, -d.y); }

// Point from one convention to another; unchanged when from == to.
inline vec2 convert(const vec2& p, YAxis from, YAxis to, float spaceHeight)
{
    return from == to ? p : flipY(p, spaceHeight);
}

// ----------------------------------------------------------------------------
// Boxes from the corner a sprite or UI element is placed by.
// ----------------------------------------------------------------------------

// (x, y) is the visual top-left corner; the box extends w right and h down.
inline AABB rectFromTopLeft(float x, float y, float w, float h, YAxis axis)
{
    return axis == YAxis::Down ? AABB(vec2(x, y), vec2(x + w, y + h))
                               : AABB(vec2(x, y - h), vec2(x + w, y));
}

// (x, y) is the visual bottom-left corner; the box extends w right and h up.
inline AABB rectFromBottomLeft(float x, float y, float w, float h, YAxis axis)
{
    return axis == YAxis::Up ? AABB(vec2(x, y), vec2(x + w, y + h))
                             : AABB(vec2(x, y - h), vec2(x + w, y));
}

// The visual corners of a box, for drawing it back out.
inline vec2 topLeft(const AABB& b, YAxis axis)
{
    return axis == YAxis::Down ? b.min : vec2(b.min.x, b.max.y);
}
inline vec2 bottomLeft(const AABB& b, YAxis axis)
{
    return axis == YAxis::Up ? b.min : vec2(b.min.x, b.max.y);
}

// ----------------------------------------------------------------------------
// Window pixels (Y down, origin top-left, as the OS reports the mouse) and
// normalized device coordinates (-1..1 on both axes).
// ----------------------------------------------------------------------------

inline vec2 windowToNdcGL(const vec2& px, float width, float height)
{
    return vec2(2.0f * px.x / width - 1.0f, 1.0f - 2.0f * px.y / height);
}
inline vec2 windowToNdcVulkan(const vec2& px, float width, float height)
{
    return vec2(2.0f * px.x / width - 1.0f, 2.0f * px.y / height - 1.0f);
}
inline vec2 ndcGLToWindow(const vec2& ndc, float width, float height)
{
    return vec2((ndc.x + 1.0f) * 0.5f * width, (1.0f - ndc.y) * 0.5f * height);
}
inline vec2 ndcVulkanToWindow(const vec2& ndc, float width, float height)
{
    return vec2((ndc.x + 1.0f) * 0.5f * width, (ndc.y + 1.0f) * 0.5f * height);
}

// Window pixel to an orthographic world that fills the window:
// world rectangle `view` (any Y convention, given by worldAxis).
inline vec2 windowToWorld(const vec2& px, float width, float height, const AABB& view, YAxis worldAxis)
{
    const float u = px.x / width;
    const float v = px.y / height; // 0 at the top of the window
    const float y = worldAxis == YAxis::Down ? view.min.y + v * view.height()
                                             : view.max.y - v * view.height();
    return vec2(view.min.x + u * view.width(), y);
}

} // namespace collision
} // namespace aae
