// SPDX-License-Identifier: MIT
#pragma once

// -----------------------------------------------------------------------------
// ui_shapes.h
// Triangles for the shapes of a draw list with smooth edges, shared by the
// OpenGL and Vulkan renderers (SetSmoothShapes). No shader is involved: along a
// curved or slanted edge the colour fades to nothing over one screen pixel,
// half of it inside the edge and half outside. An edge that lies exactly on a
// pixel border therefore stays perfectly sharp.
//
// `pixel` is the size of one real screen pixel in UI units (1 / framebuffer
// scale). V is the renderer's vertex: an aggregate { x, y, r, g, b, a } with
// straight (not premultiplied) alpha.
// -----------------------------------------------------------------------------

#include "MathUtils.h"
#include "rect2d.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace UIShapes
{
    template<class V> V Vertex(const Vec2& p, const Vec4& c, float coverage)
    {
        return V{ p.x, p.y, c.x, c.y, c.z, c.w * coverage };
    }

    template<class V> void Quad(std::vector<V>& out, const V& a, const V& b, const V& c, const V& d)
    {
        out.push_back(a); out.push_back(b); out.push_back(c);
        out.push_back(c); out.push_back(d); out.push_back(a);
    }

    // Steps of an arc so that it strays from the true circle by at most 0.1 pixel.
    inline int ArcSteps(float radius, float pixel, float angle)
    {
        const float r = (std::max)(1.f, radius / (std::max)(pixel, 1.0e-4f));
        const float step = 2.f * std::acos((std::max)(0.f, 1.f - 0.1f / r));
        return (std::min)(128, (std::max)(2, (int)std::ceil(angle / (std::max)(step, 1.0e-3f))));
    }

    // The outline of a rounded rectangle moved inward by `inset` (negative: outward).
    // Always the same number of points for one `steps`, so two outlines can be joined.
    inline void RoundRectLoop(const Rect2D& r, float radius, float inset, int steps, std::vector<Vec2>& out)
    {
        out.clear();
        const float arc = radius - inset;
        const float left = r.x, top = r.y, right = r.x + r.width, bottom = r.y + r.height;
        const Vec2 centre[4] = { Vec2(right - radius, top + radius), Vec2(right - radius, bottom - radius),
                                 Vec2(left + radius, bottom - radius), Vec2(left + radius, top + radius) };
        const Vec2 corner[4] = { Vec2(right - inset, top + inset), Vec2(right - inset, bottom - inset),
                                 Vec2(left + inset, bottom - inset), Vec2(left + inset, top + inset) };
        for (int k = 0; k < 4; ++k)
            for (int i = 0; i <= steps; ++i)
            {
                const float a = ((float)k - 1.f + (float)i / (float)steps) * 1.57079633f;
                out.push_back(arc > 0.f ? Vec2(centre[k].x + std::cos(a) * arc, centre[k].y + std::sin(a) * arc) : corner[k]);
            }
    }

    inline void CircleLoop(const Vec2& centre, float radius, int steps, std::vector<Vec2>& out)
    {
        out.clear();
        for (int i = 0; i < steps; ++i)
        {
            const float a = 6.2831853f * (float)i / (float)steps;
            out.push_back(Vec2(centre.x + std::cos(a) * radius, centre.y + std::sin(a) * radius));
        }
    }

    // The band between two outlines. colour(point) gives the colour, the coverages its share.
    template<class V, class Colour>
    void Band(std::vector<V>& out, const std::vector<Vec2>& a, float coverA, const std::vector<Vec2>& b, float coverB,
        const Colour& colour)
    {
        const size_t n = a.size();
        for (size_t i = 0; i < n; ++i)
        {
            const size_t j = (i + 1) % n;
            Quad(out, Vertex<V>(a[i], colour(a[i]), coverA), Vertex<V>(a[j], colour(a[j]), coverA),
                Vertex<V>(b[j], colour(b[j]), coverB), Vertex<V>(b[i], colour(b[i]), coverB));
        }
    }

    template<class V, class Colour>
    void Fan(std::vector<V>& out, const Vec2& centre, const std::vector<Vec2>& loop, const Colour& colour)
    {
        const V middle = Vertex<V>(centre, colour(centre), 1.f);
        for (size_t i = 0; i < loop.size(); ++i)
        {
            const size_t j = (i + 1) % loop.size();
            out.push_back(middle);
            out.push_back(Vertex<V>(loop[i], colour(loop[i]), 1.f));
            out.push_back(Vertex<V>(loop[j], colour(loop[j]), 1.f));
        }
    }

    // Where a stroke of this thickness fades in and out, measured from its outer edge.
    // A stroke thinner than a pixel becomes a pixel-wide one of less coverage.
    struct Stroke
    {
        float outer, outerFull, innerFull, inner, cover;
        Stroke(float thickness, float pixel)
            : outer(-pixel * .5f), outerFull(pixel * .5f), innerFull(thickness - pixel * .5f),
              inner(thickness + pixel * .5f), cover(1.f)
        {
            if (innerFull < outerFull)
            {
                outerFull = innerFull = thickness * .5f;
                cover = thickness / pixel;
            }
        }
    };

    template<class V>
    void RoundRect(std::vector<V>& out, const Rect2D& rect, const Vec4& top, const Vec4& bottom, float radius, float pixel)
    {
        if (rect.width <= 0.f || rect.height <= 0.f) return;
        radius = (std::min)(radius, (std::min)(rect.width, rect.height) * .5f);
        const float half = (std::min)(pixel, (std::min)(rect.width, rect.height)) * .5f;
        const auto colour = [&](const Vec2& p)
        {
            const float t = (std::min)(1.f, (std::max)(0.f, (p.y - rect.y) / rect.height));
            return Vec4(top.x + (bottom.x - top.x) * t, top.y + (bottom.y - top.y) * t,
                top.z + (bottom.z - top.z) * t, top.w + (bottom.w - top.w) * t);
        };
        const int steps = ArcSteps(radius, pixel, 1.57079633f);
        std::vector<Vec2> full, edge;
        RoundRectLoop(rect, radius, half, steps, full);
        RoundRectLoop(rect, radius, -half, steps, edge);
        Fan(out, Vec2(rect.x + rect.width * .5f, rect.y + rect.height * .5f), full, colour);
        Band(out, full, 1.f, edge, 0.f, colour);
    }

    template<class V>
    void RoundRectBorder(std::vector<V>& out, const Rect2D& rect, const Vec4& color, float thickness, float radius, float pixel)
    {
        if (thickness <= 0.f || rect.width <= 0.f || rect.height <= 0.f) return;
        if (2.f * thickness >= (std::min)(rect.width, rect.height))
        {
            RoundRect(out, rect, color, color, radius, pixel);
            return;
        }
        radius = (std::min)(radius, (std::min)(rect.width, rect.height) * .5f);
        const Stroke s(thickness, pixel);
        const auto colour = [&](const Vec2&) { return color; };
        const int steps = ArcSteps(radius, pixel, 1.57079633f);
        std::vector<Vec2> a, b, c, d;
        RoundRectLoop(rect, radius, s.outer, steps, a);
        RoundRectLoop(rect, radius, s.outerFull, steps, b);
        RoundRectLoop(rect, radius, s.innerFull, steps, c);
        RoundRectLoop(rect, radius, s.inner, steps, d);
        Band(out, a, 0.f, b, s.cover, colour);
        if (s.innerFull > s.outerFull) Band(out, b, s.cover, c, s.cover, colour);
        Band(out, c, s.cover, d, 0.f, colour);
    }

    template<class V>
    void Circle(std::vector<V>& out, const Vec2& centre, float radius, const Vec4& color, int segments, float pixel)
    {
        if (radius <= 0.f) return;
        const auto colour = [&](const Vec2&) { return color; };
        const int steps = segments > 0 ? segments : (std::max)(12, ArcSteps(radius, pixel, 6.2831853f));
        const float half = (std::min)(pixel * .5f, radius);
        std::vector<Vec2> full, edge;
        CircleLoop(centre, radius - half, steps, full);
        CircleLoop(centre, radius + half, steps, edge);
        Fan(out, centre, full, colour);
        Band(out, full, 1.f, edge, 0.f, colour);
    }

    template<class V>
    void CircleBorder(std::vector<V>& out, const Vec2& centre, float radius, const Vec4& color, float thickness, int segments, float pixel)
    {
        if (radius <= 0.f || thickness <= 0.f) return;
        if (thickness >= radius)
        {
            Circle(out, centre, radius, color, segments, pixel);
            return;
        }
        const Stroke s(thickness, pixel);
        const auto colour = [&](const Vec2&) { return color; };
        const int steps = segments > 0 ? segments : (std::max)(12, ArcSteps(radius, pixel, 6.2831853f));
        std::vector<Vec2> a, b, c, d;
        CircleLoop(centre, radius - s.outer, steps, a);
        CircleLoop(centre, radius - s.outerFull, steps, b);
        CircleLoop(centre, radius - s.innerFull, steps, c);
        CircleLoop(centre, (std::max)(0.f, radius - s.inner), steps, d);
        Band(out, a, 0.f, b, s.cover, colour);
        if (s.innerFull > s.outerFull) Band(out, b, s.cover, c, s.cover, colour);
        Band(out, c, s.cover, d, 0.f, colour);
    }

    // True for a line that needs smoothing: not horizontal and not vertical.
    inline bool IsSlanted(const Vec2& p0, const Vec2& p1)
    {
        return std::abs(p1.x - p0.x) > 1.0e-3f && std::abs(p1.y - p0.y) > 1.0e-3f;
    }

    template<class V>
    void Line(std::vector<V>& out, const Vec2& p0, const Vec2& p1, const Vec4& color, float thickness, float pixel)
    {
        const float dx = p1.x - p0.x, dy = p1.y - p0.y, length = std::sqrt(dx * dx + dy * dy);
        if (thickness <= 0.f || length <= 1.0e-3f) return;
        const Vec2 along(dx / length, dy / length), across(-along.y, along.x);
        // The same profile across the line and along it, so its ends are smooth too.
        const Stroke w(thickness, pixel), l(length, pixel);
        const float acrossAt[4] = { w.outer, w.outerFull, w.innerFull, w.inner }, alongAt[4] = { l.outer, l.outerFull, l.innerFull, l.inner };
        const float acrossCover[4] = { 0.f, w.cover, w.cover, 0.f }, alongCover[4] = { 0.f, l.cover, l.cover, 0.f };
        const auto at = [&](int i, int j)
        {
            const float u = alongAt[i], v = acrossAt[j] - thickness * .5f;
            return Vertex<V>(Vec2(p0.x + along.x * u + across.x * v, p0.y + along.y * u + across.y * v), color,
                alongCover[i] * acrossCover[j]);
        };
        for (int i = 0; i < 3; ++i)
            for (int j = 0; j < 3; ++j)
                Quad(out, at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1));
    }

    // ---- Straight thin lines at a fractional scale -------------------------------
    // A one unit line at 75% or 150% covers 0.75 or 1.5 pixels and so would vanish or
    // change its thickness with its place. These give it whole pixels, at least one.

    inline float SnapEdge(float value, float pixel) { return std::floor(value / pixel + .5f) * pixel; }
    inline float SnapThickness(float value, float pixel) { return (std::max)(1.f, std::floor(value / pixel + .5f)) * pixel; }

    // A filled rectangle thinner than two pixels is a line.
    inline Rect2D SnapThinRect(const Rect2D& r, float pixel)
    {
        Rect2D out = r;
        if (r.width > 0.f && r.width < 2.f * pixel)
        {
            out.x = SnapEdge(r.x, pixel);
            out.width = SnapThickness(r.width, pixel);
        }
        if (r.height > 0.f && r.height < 2.f * pixel)
        {
            out.y = SnapEdge(r.y, pixel);
            out.height = SnapThickness(r.height, pixel);
        }
        return out;
    }

    // The frame of a straight border, its edges on pixel borders.
    inline Rect2D SnapFrame(const Rect2D& r, float pixel)
    {
        const float x0 = SnapEdge(r.x, pixel), y0 = SnapEdge(r.y, pixel);
        return Rect2D(x0, y0, SnapEdge(r.x + r.width, pixel) - x0, SnapEdge(r.y + r.height, pixel) - y0);
    }
}
