// SPDX-License-Identifier: MIT
// collision2d.cpp: see collision2d.h.

#include "collision2d.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include "det.h"

// No fused multiply-add in this file, whatever the build's default (see fp_strict.h).
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#endif

namespace aae {
namespace collision {

namespace {

constexpr float kEps = 1e-8f;
constexpr float kInf = std::numeric_limits<float>::infinity();

vec2 centroid(const ConvexPolygon& poly)
{
    vec2 sum(0.0f, 0.0f);
    for (std::size_t i = 0; i < poly.count; ++i)
        sum += poly[i];
    return poly.count ? sum / static_cast<float>(poly.count) : sum;
}

// Unit normal of edge i (points i -> i+1) facing away from `inside`.
// Zero for a zero-length edge.
vec2 outwardNormal(const ConvexPolygon& poly, std::size_t i, const vec2& inside)
{
    const vec2& p0 = poly[i];
    const vec2& p1 = poly[(i + 1) % poly.count];
    vec2 n = math::normalize(math::perp(p1 - p0));
    if (math::dot(n, p0 - inside) < 0.0f)
        n = -n;
    return n;
}

void project(const ConvexPolygon& poly, const vec2& axis, float& lo, float& hi)
{
    lo = kInf;
    hi = -kInf;
    for (std::size_t i = 0; i < poly.count; ++i) {
        const float d = math::dot(axis, poly[i]);
        lo = std::min(lo, d);
        hi = std::max(hi, d);
    }
}

// Separating-axis test over the edge normals of `a`. False on a separating
// axis; otherwise lowers bestDepth / bestAxis to the smallest push-out found.
bool satEdges(const ConvexPolygon& a, const ConvexPolygon& b, float& bestDepth, vec2& bestAxis)
{
    for (std::size_t i = 0; i < a.count; ++i) {
        const vec2 edge = a[(i + 1) % a.count] - a[i];
        const vec2 axis = math::normalize(math::perp(edge));
        if (math::length2(axis) == 0.0f)
            continue; // repeated point
        float minA, maxA, minB, maxB;
        project(a, axis, minA, maxA);
        project(b, axis, minB, maxB);
        const float depth = std::min(maxA - minB, maxB - minA);
        if (depth < 0.0f)
            return false;
        if (depth < bestDepth) {
            bestDepth = depth;
            bestAxis = axis;
        }
    }
    return true;
}

// Nearest point on the polygon outline, and the edge it lies on.
vec2 closestOnOutline(const ConvexPolygon& poly, const vec2& p, std::size_t& edgeOut)
{
    vec2 best = poly.count ? poly[0] : vec2(0.0f, 0.0f);
    float bestD2 = kInf;
    edgeOut = 0;
    for (std::size_t i = 0; i < poly.count; ++i) {
        const vec2 q = closestPoint(Segment(poly[i], poly[(i + 1) % poly.count]), p);
        const float d2 = math::length2(q - p);
        if (d2 < bestD2) {
            bestD2 = d2;
            best = q;
            edgeOut = i;
        }
    }
    return best;
}

// Slab test of o + t*d against a box for t in [0, tMax]. On a hit gives the
// entry t and the face normal it enters through (zero if o starts inside).
bool slab(const vec2& o, const vec2& d, const AABB& box, float tMax, float& tHit, vec2& normal)
{
    float tmin = 0.0f;
    float tmax = tMax;
    normal = vec2(0.0f, 0.0f);
    for (int axis = 0; axis < 2; ++axis) {
        const float oa = axis ? o.y : o.x;
        const float da = axis ? d.y : d.x;
        const float lo = axis ? box.min.y : box.min.x;
        const float hi = axis ? box.max.y : box.max.x;
        if (std::fabs(da) < kEps) {
            if (oa < lo || oa > hi)
                return false;
            continue;
        }
        float t1 = (lo - oa) / da;
        float t2 = (hi - oa) / da;
        float face = -1.0f; // entering through the low face
        if (t1 > t2) {
            std::swap(t1, t2);
            face = 1.0f;
        }
        if (t1 > tmin) {
            tmin = t1;
            normal = axis ? vec2(0.0f, face) : vec2(face, 0.0f);
        }
        tmax = std::min(tmax, t2);
        if (tmin > tmax)
            return false;
    }
    tHit = tmin;
    return true;
}

bool between(float v, float a, float b)
{
    return v >= std::min(a, b) && v <= std::max(a, b);
}

bool onSegmentBox(const Segment& s, const vec2& p)
{
    return between(p.x, s.a.x, s.b.x) && between(p.y, s.a.y, s.b.y);
}

// A ray with no direction hits only when it starts inside.
bool pointHit(const Ray& ray, bool inside, RayHit& out)
{
    if (!inside)
        return false;
    out.distance = 0.0f;
    out.point = ray.origin;
    out.normal = vec2(0.0f, 0.0f);
    return true;
}

Contact flipped(Contact c)
{
    c.normal = -c.normal;
    return c;
}

// Ray against a capsule core a-b with radius r. The origin is outside.
bool raycastCapsuleOutside(const Ray& ray, const vec2& a, const vec2& b, float r, RayHit& out)
{
    bool hit = false;
    RayHit h;
    auto keep = [&]() {
        if (!hit || h.distance < out.distance) {
            out = h;
            hit = true;
        }
    };
    if (raycast(ray, Circle(a, r), h))
        keep();
    if (raycast(ray, Circle(b, r), h))
        keep();
    const vec2 ab = b - a;
    if (math::length2(ab) > kEps) {
        if (r > 0.0f) {
            const vec2 side = math::normalize(math::perp(ab)) * r;
            if (raycast(ray, Segment(a + side, b + side), h))
                keep();
            if (raycast(ray, Segment(a - side, b - side), h))
                keep();
        } else if (raycast(ray, Segment(a, b), h)) {
            keep(); // radius 0: the capsule is its segment
        }
    }
    return hit;
}

bool insideCapsule(const vec2& a, const vec2& b, float r, const vec2& p)
{
    return math::length2(closestPoint(Segment(a, b), p) - p) <= r * r;
}

void startInside(const Ray& ray, RayHit& out)
{
    out.distance = 0.0f;
    out.point = ray.origin;
    out.normal = -ray.direction;
}

// Ray against a rounded convex core: 1 point (circle), 2 (capsule) or 3 or
// more (polygon, plus a capsule on each edge when radius > 0).
bool raycastRounded(const Ray& ray, const vec2* core, std::size_t n, float radius, RayHit& out)
{
    if (n == 0)
        return false;
    if (n == 1)
        return raycast(ray, Circle(core[0], radius), out);
    if (n == 2) {
        const bool inside = insideCapsule(core[0], core[1], radius, ray.origin);
        if (math::length2(ray.direction) == 0.0f)
            return pointHit(ray, inside, out);
        if (inside) {
            startInside(ray, out);
            return true;
        }
        return raycastCapsuleOutside(ray, core[0], core[1], radius, out);
    }

    const ConvexPolygon poly(core, n);
    bool hit = raycast(ray, poly, out);
    if (radius <= 0.0f || (hit && out.distance == 0.0f))
        return hit;
    for (std::size_t i = 0; i < n; ++i) {
        const vec2& a = core[i];
        const vec2& b = core[(i + 1) % n];
        RayHit h;
        if (insideCapsule(a, b, radius, ray.origin)) {
            if (math::length2(ray.direction) == 0.0f)
                return pointHit(ray, true, out);
            startInside(ray, out);
            return true;
        }
        if (raycastCapsuleOutside(ray, a, b, radius, h) && (!hit || h.distance < out.distance)) {
            out = h;
            hit = true;
        }
    }
    return hit;
}

} // namespace

// ----------------------------------------------------------------------------
// Helpers
// ----------------------------------------------------------------------------

float cross(const vec2& a, const vec2& b) { return a.x * b.y - a.y * b.x; }

vec2 closestPoint(const AABB& box, const vec2& p) { return math::clamp(p, box.min, box.max); }

vec2 closestPoint(const Segment& s, const vec2& p)
{
    const vec2 ab = s.b - s.a;
    const float len2 = math::length2(ab);
    if (len2 <= kEps)
        return s.a;
    const float t = math::clamp(math::dot(p - s.a, ab) / len2, 0.0f, 1.0f);
    return s.a + ab * t;
}

vec2 closestPoint(const Circle& c, const vec2& p)
{
    const vec2 dir = math::normalize(p - c.center);
    return c.center + dir * c.radius;
}

vec2 closestPointOnEdge(const ConvexPolygon& poly, const vec2& p)
{
    std::size_t edge;
    return closestOnOutline(poly, p, edge);
}

float distance(const Segment& s, const vec2& p) { return math::length(closestPoint(s, p) - p); }

AABB boundsOf(const Circle& c) { return AABB::fromCenter(c.center, vec2(c.radius, c.radius)); }

AABB boundsOf(const Segment& s) { return AABB(s.a, s.b); }

AABB boundsOf(const ConvexPolygon& poly)
{
    if (poly.count == 0)
        return AABB();
    AABB box(poly[0], poly[0]);
    for (std::size_t i = 1; i < poly.count; ++i) {
        box.min = math::min(box.min, poly[i]);
        box.max = math::max(box.max, poly[i]);
    }
    return box;
}

vec2 closestPoint(const Capsule& c, const vec2& p)
{
    const vec2 q = closestPoint(Segment(c.a, c.b), p);
    return q + math::normalize(p - q) * c.radius;
}

AABB boundsOf(const Capsule& c)
{
    const vec2 r(c.radius, c.radius);
    return AABB(math::min(c.a, c.b) - r, math::max(c.a, c.b) + r);
}

std::size_t convexHull(const vec2* in, std::size_t n, vec2* out)
{
    // Sort an index list (sorting vec2 itself would meet MathUtils' own swap),
    // by x then y with exact comparisons, then drop repeated points.
    std::vector<std::size_t> order(n);
    for (std::size_t i = 0; i < n; ++i)
        order[i] = i;
    std::sort(order.begin(), order.end(), [in](std::size_t i, std::size_t j) {
        return in[i].x < in[j].x || (in[i].x == in[j].x && (in[i].y < in[j].y || (in[i].y == in[j].y && i < j)));
    });
    std::vector<vec2> pts;
    pts.reserve(n);
    for (std::size_t i : order) {
        if (!std::isfinite(in[i].x) || !std::isfinite(in[i].y))
            continue; // NaN or infinite points are left out
        if (pts.empty() || pts.back().x != in[i].x || pts.back().y != in[i].y)
            pts.push_back(in[i]);
    }
    const std::size_t m = pts.size();
    if (m <= 1) {
        if (m == 1)
            out[0] = pts[0];
        return m;
    }

    // Andrew's monotone chain: lower hull left to right, then upper hull back.
    std::vector<vec2> hull(2 * m);
    std::size_t k = 0;
    for (std::size_t i = 0; i < m; ++i) {
        while (k >= 2 && cross(hull[k - 1] - hull[k - 2], pts[i] - hull[k - 2]) <= 0.0f)
            --k;
        hull[k++] = pts[i];
    }
    for (std::size_t i = m - 1, lower = k + 1; i-- > 0;) {
        while (k >= lower && cross(hull[k - 1] - hull[k - 2], pts[i] - hull[k - 2]) <= 0.0f)
            --k;
        hull[k++] = pts[i];
    }
    --k; // the last point repeats the first
    k = std::min(k, m); // a hull never has more points than its input
    std::copy(hull.begin(), hull.begin() + static_cast<std::ptrdiff_t>(k), out);
    return k;
}

OrientedBox makeOrientedBox(const vec2& center, const vec2& halfSize, float angle)
{
    float s, c;
    physics::det::sincos(angle, s, c);
    const vec2 local[4] = { vec2(-halfSize.x, -halfSize.y), vec2(halfSize.x, -halfSize.y),
                            vec2(halfSize.x, halfSize.y), vec2(-halfSize.x, halfSize.y) };
    OrientedBox box;
    for (int i = 0; i < 4; ++i)
        box.points[i] = center + vec2(c * local[i].x - s * local[i].y, s * local[i].x + c * local[i].y);
    return box;
}

void corners(const AABB& box, vec2 out[4])
{
    out[0] = vec2(box.min.x, box.min.y);
    out[1] = vec2(box.max.x, box.min.y);
    out[2] = vec2(box.max.x, box.max.y);
    out[3] = vec2(box.min.x, box.max.y);
}

// ----------------------------------------------------------------------------
// Containment
// ----------------------------------------------------------------------------

bool contains(const AABB& box, const vec2& p)
{
    return p.x >= box.min.x && p.x <= box.max.x && p.y >= box.min.y && p.y <= box.max.y;
}

bool contains(const Circle& c, const vec2& p)
{
    return math::length2(p - c.center) <= c.radius * c.radius;
}

bool contains(const ConvexPolygon& poly, const vec2& p)
{
    if (poly.count < 3)
        return false;
    bool pos = false, neg = false;
    for (std::size_t i = 0; i < poly.count; ++i) {
        const float c = cross(poly[(i + 1) % poly.count] - poly[i], p - poly[i]);
        pos |= c > 0.0f;
        neg |= c < 0.0f;
        if (pos && neg)
            return false;
    }
    return true;
}

bool contains(const Capsule& c, const vec2& p) { return insideCapsule(c.a, c.b, c.radius, p); }

bool onSegment(const Segment& s, const vec2& p, float tolerance)
{
    return math::length2(closestPoint(s, p) - p) <= tolerance * tolerance;
}

// ----------------------------------------------------------------------------
// Overlaps
// ----------------------------------------------------------------------------

bool overlaps(const AABB& a, const AABB& b)
{
    return a.min.x <= b.max.x && a.max.x >= b.min.x &&
           a.min.y <= b.max.y && a.max.y >= b.min.y;
}

bool overlaps(const Circle& a, const Circle& b)
{
    const float r = a.radius + b.radius;
    return math::length2(b.center - a.center) <= r * r;
}

bool overlaps(const Circle& c, const AABB& box)
{
    return contains(c, closestPoint(box, c.center));
}

bool overlaps(const Segment& a, const Segment& b)
{
    const float o1 = cross(a.b - a.a, b.a - a.a);
    const float o2 = cross(a.b - a.a, b.b - a.a);
    const float o3 = cross(b.b - b.a, a.a - b.a);
    const float o4 = cross(b.b - b.a, a.b - b.a);

    if (((o1 > 0.0f && o2 < 0.0f) || (o1 < 0.0f && o2 > 0.0f)) &&
        ((o3 > 0.0f && o4 < 0.0f) || (o3 < 0.0f && o4 > 0.0f)))
        return true;

    // Touching or collinear cases.
    return (o1 == 0.0f && onSegmentBox(a, b.a)) ||
           (o2 == 0.0f && onSegmentBox(a, b.b)) ||
           (o3 == 0.0f && onSegmentBox(b, a.a)) ||
           (o4 == 0.0f && onSegmentBox(b, a.b));
}

bool overlaps(const Segment& s, const Circle& c)
{
    return contains(c, closestPoint(s, c.center));
}

bool overlaps(const Segment& s, const AABB& box)
{
    float t;
    vec2 n;
    return slab(s.a, s.b - s.a, box, 1.0f, t, n);
}

bool overlaps(const Segment& s, const ConvexPolygon& poly)
{
    if (poly.count < 3)
        return false;
    // The polygon's edge normals plus the segment's normal separate a segment
    // from a convex polygon, so the 2-point view is enough here.
    const vec2 pts[2] = { s.a, s.b };
    const ConvexPolygon seg(pts);
    float depth = kInf;
    vec2 axis;
    return satEdges(seg, poly, depth, axis) && satEdges(poly, seg, depth, axis);
}

bool overlaps(const ConvexPolygon& a, const ConvexPolygon& b)
{
    if (a.count < 3 || b.count < 3)
        return false;
    float depth = kInf;
    vec2 axis;
    return satEdges(a, b, depth, axis) && satEdges(b, a, depth, axis);
}

bool overlaps(const AABB& box, const ConvexPolygon& poly)
{
    vec2 pts[4];
    corners(box, pts);
    return overlaps(ConvexPolygon(pts), poly);
}

bool overlaps(const Circle& c, const ConvexPolygon& poly)
{
    if (poly.count < 3)
        return false;
    return contains(poly, c.center) || contains(c, closestPointOnEdge(poly, c.center));
}

// ----------------------------------------------------------------------------
// Contacts
// ----------------------------------------------------------------------------

bool collide(const Circle& a, const Circle& b, Contact& out)
{
    const vec2 d = b.center - a.center;
    const float r = a.radius + b.radius;
    const float d2 = math::length2(d);
    if (d2 > r * r)
        return false;
    const float dist = std::sqrt(d2);
    out.normal = dist > kEps ? d / dist : vec2(1.0f, 0.0f); // same centre: pick +x
    out.depth = r - dist;
    out.point = a.center + out.normal * (a.radius - out.depth * 0.5f);
    return true;
}

bool collide(const AABB& a, const AABB& b, Contact& out)
{
    const float ox = std::min(a.max.x, b.max.x) - std::max(a.min.x, b.min.x);
    const float oy = std::min(a.max.y, b.max.y) - std::max(a.min.y, b.min.y);
    if (ox < 0.0f || oy < 0.0f)
        return false;

    const vec2 d = b.center() - a.center();
    if (ox <= oy) {
        out.normal = vec2(d.x >= 0.0f ? 1.0f : -1.0f, 0.0f);
        out.depth = ox;
    } else {
        out.normal = vec2(0.0f, d.y >= 0.0f ? 1.0f : -1.0f);
        out.depth = oy;
    }
    // Centre of the overlap region.
    out.point = (math::max(a.min, b.min) + math::min(a.max, b.max)) * 0.5f;
    return true;
}

bool collide(const Circle& a, const AABB& b, Contact& out)
{
    const vec2 c = a.center;
    const vec2 q = closestPoint(b, c);
    const vec2 d = q - c;
    const float d2 = math::length2(d);
    if (d2 > a.radius * a.radius)
        return false;

    if (d2 > kEps) {
        const float dist = std::sqrt(d2);
        out.normal = d / dist;
        out.depth = a.radius - dist;
        out.point = q;
        return true;
    }

    // Centre inside the box: leave through the nearest face.
    const float toMinX = c.x - b.min.x;
    const float toMaxX = b.max.x - c.x;
    const float toMinY = c.y - b.min.y;
    const float toMaxY = b.max.y - c.y;
    float best = toMinX;
    out.normal = vec2(1.0f, 0.0f); // circle leaves by min.x, box moves +x
    if (toMaxX < best) { best = toMaxX; out.normal = vec2(-1.0f, 0.0f); }
    if (toMinY < best) { best = toMinY; out.normal = vec2(0.0f, 1.0f); }
    if (toMaxY < best) { best = toMaxY; out.normal = vec2(0.0f, -1.0f); }
    out.depth = a.radius + best;
    out.point = c;
    return true;
}

bool collide(const AABB& a, const Circle& b, Contact& out)
{
    Contact c;
    if (!collide(b, a, c))
        return false;
    out = flipped(c);
    return true;
}

bool collide(const ConvexPolygon& a, const ConvexPolygon& b, Contact& out)
{
    if (a.count < 3 || b.count < 3)
        return false;
    float depth = kInf;
    vec2 axis(1.0f, 0.0f);
    if (!satEdges(a, b, depth, axis) || !satEdges(b, a, depth, axis))
        return false;

    if (math::dot(centroid(b) - centroid(a), axis) < 0.0f)
        axis = -axis;

    // The vertex of B furthest into A along the normal.
    std::size_t deepest = 0;
    float lowest = kInf;
    for (std::size_t i = 0; i < b.count; ++i) {
        const float d = math::dot(b[i], axis);
        if (d < lowest) {
            lowest = d;
            deepest = i;
        }
    }
    out.normal = axis;
    out.depth = depth;
    out.point = b[deepest];
    return true;
}

bool collide(const Circle& a, const ConvexPolygon& b, Contact& out)
{
    if (b.count < 3)
        return false;
    std::size_t edge;
    const vec2 q = closestOnOutline(b, a.center, edge);
    const vec2 d = q - a.center;
    const float d2 = math::length2(d);
    const bool inside = contains(b, a.center);
    if (!inside && d2 > a.radius * a.radius)
        return false;

    const float dist = std::sqrt(d2);
    if (dist > kEps) {
        // Outside: B is toward q. Inside: the circle leaves through q, so B moves the other way.
        out.normal = inside ? -d / dist : d / dist;
    } else {
        // Centre exactly on the outline: use the edge normal.
        const vec2 n = b.count >= 3 ? outwardNormal(b, edge, centroid(b)) : vec2(1.0f, 0.0f);
        out.normal = -n;
    }
    out.depth = inside ? a.radius + dist : a.radius - dist;
    out.point = q;
    return true;
}

bool collide(const ConvexPolygon& a, const Circle& b, Contact& out)
{
    Contact c;
    if (!collide(b, a, c))
        return false;
    out = flipped(c);
    return true;
}

bool collide(const AABB& a, const ConvexPolygon& b, Contact& out)
{
    vec2 pts[4];
    corners(a, pts);
    return collide(ConvexPolygon(pts), b, out);
}

bool collide(const ConvexPolygon& a, const AABB& b, Contact& out)
{
    vec2 pts[4];
    corners(b, pts);
    return collide(a, ConvexPolygon(pts), out);
}

// ----------------------------------------------------------------------------
// Rounded cores: capsule contacts (and, later, casts)
// ----------------------------------------------------------------------------
// A shape seen as a core of 1 point (circle), 2 (segment, capsule) or 3+ (box,
// polygon) plus a radius.

namespace {

std::size_t edgeCount(std::size_t n) { return n >= 3 ? n : 1; }

Segment coreEdge(const vec2* p, std::size_t n, std::size_t i)
{
    if (n == 1)
        return Segment(p[0], p[0]);
    if (n == 2)
        return Segment(p[0], p[1]);
    return Segment(p[i], p[(i + 1) % n]);
}

bool coresIntersect(const vec2* a, std::size_t na, const vec2* b, std::size_t nb)
{
    for (std::size_t i = 0; i < edgeCount(na); ++i)
        for (std::size_t j = 0; j < edgeCount(nb); ++j)
            if (overlaps(coreEdge(a, na, i), coreEdge(b, nb, j)))
                return true;
    return (nb >= 3 && contains(ConvexPolygon(b, nb), a[0])) ||
           (na >= 3 && contains(ConvexPolygon(a, na), b[0]));
}

// Closest points between two cores that do not intersect: the nearest
// vertex-to-edge pair, both ways (pa on A, pb on B). pbMiddle is the mean of
// B's points over every pair within a small tolerance of the nearest, so two
// parallel sides give the middle of where they face each other.
float coreDistance2(const vec2* a, std::size_t na, const vec2* b, std::size_t nb,
                    vec2& pa, vec2& pb, vec2& pbMiddle)
{
    float best = kInf;
    auto visit = [&](auto&& f) {
        for (std::size_t i = 0; i < na; ++i)
            for (std::size_t j = 0; j < edgeCount(nb); ++j)
                f(a[i], closestPoint(coreEdge(b, nb, j), a[i]));
        for (std::size_t j = 0; j < nb; ++j)
            for (std::size_t i = 0; i < edgeCount(na); ++i)
                f(closestPoint(coreEdge(a, na, i), b[j]), b[j]);
    };
    visit([&](const vec2& qa, const vec2& qb) {
        const float d2 = math::length2(qb - qa);
        if (d2 < best) { best = d2; pa = qa; pb = qb; }
    });

    // Tolerance grows with the coordinates' size, so ties survive rounding.
    const float scale = std::max(std::max(std::fabs(a[0].x), std::fabs(a[0].y)),
                                 std::max(std::fabs(b[0].x), std::fabs(b[0].y)));
    const float limit = std::sqrt(best) + 1e-5f * (1.0f + scale);
    vec2 sum(0.0f, 0.0f);
    float count = 0.0f;
    visit([&](const vec2& qa, const vec2& qb) {
        if (math::length(qb - qa) <= limit) {
            sum += qb;
            count += 1.0f;
        }
    });
    pbMiddle = count > 0.0f ? sum / count : pb;
    return best;
}

// Least push-out of B from A over the edge normals of both cores, for cores
// that intersect. normal points from A to B.
void coreSat(const vec2* a, std::size_t na, const vec2* b, std::size_t nb, float& depth, vec2& normal)
{
    depth = kInf;
    normal = vec2(1.0f, 0.0f); // two equal points: pick +x, as collide(Circle, Circle) does
    const ConvexPolygon pa(a, na), pb(b, nb);
    for (int side = 0; side < 2; ++side) {
        const vec2* p = side ? b : a;
        const std::size_t n = side ? nb : na;
        if (n < 2)
            continue;
        for (std::size_t i = 0; i < edgeCount(n); ++i) {
            const Segment e = coreEdge(p, n, i);
            const vec2 axis = math::normalize(math::perp(e.b - e.a));
            if (math::length2(axis) == 0.0f)
                continue;
            float minA, maxA, minB, maxB;
            project(pa, axis, minA, maxA);
            project(pb, axis, minB, maxB);
            const float pushPos = maxA - minB; // move B along +axis
            const float pushNeg = maxB - minA; // move B along -axis
            const float d = std::max(0.0f, std::min(pushPos, pushNeg));
            if (d < depth) {
                depth = d;
                normal = pushPos <= pushNeg ? axis : -axis;
            }
        }
    }
    if (depth == kInf)
        depth = 0.0f;
}

bool collideRounded(const vec2* a, std::size_t na, float ra,
                    const vec2* b, std::size_t nb, float rb, Contact& out)
{
    const float r = ra + rb;
    vec2 pa, pb, pbMiddle;
    const bool crossing = coresIntersect(a, na, b, nb);
    const float d2 = crossing ? 0.0f : coreDistance2(a, na, b, nb, pa, pb, pbMiddle);
    if (!crossing && d2 > r * r)
        return false;

    // The contact point is on B's surface, in the middle of the touching region.
    const float d = std::sqrt(d2);
    if (!crossing && d > kEps) {
        out.normal = (pb - pa) / d;
        out.depth = r - d;
        out.point = pbMiddle - out.normal * rb;
        return true;
    }

    float coreDepth;
    coreSat(a, na, b, nb, coreDepth, out.normal);
    out.depth = coreDepth + r;
    // Along the normal: B's deepest core point, moved to B's surface. Across it:
    // the middle of where the two cores overlap.
    const vec2 tangent = math::perp(out.normal);
    float deepest = kInf;
    for (std::size_t i = 0; i < nb; ++i)
        deepest = std::min(deepest, math::dot(b[i], out.normal));
    float loA, hiA, loB, hiB;
    project(ConvexPolygon(a, na), tangent, loA, hiA);
    project(ConvexPolygon(b, nb), tangent, loB, hiB);
    const float across = (std::max(loA, loB) + std::min(hiA, hiB)) * 0.5f;
    out.point = tangent * across + out.normal * (deepest - rb);
    return true;
}

// Calls f(points, count, radius) with the shape's core. Polygons with fewer
// than 3 points give false without calling f.
template<class F> bool withCore(const Circle& c, F f) { return f(&c.center, std::size_t(1), c.radius); }
template<class F> bool withCore(const Segment& s, F f)
{
    const vec2 p[2] = { s.a, s.b };
    return f(p, std::size_t(2), 0.0f);
}
template<class F> bool withCore(const Capsule& c, F f)
{
    const vec2 p[2] = { c.a, c.b };
    return f(p, std::size_t(2), c.radius);
}
template<class F> bool withCore(const AABB& box, F f)
{
    vec2 p[4];
    corners(box, p);
    return f(p, std::size_t(4), 0.0f);
}
template<class F> bool withCore(const ConvexPolygon& poly, F f)
{
    return poly.count >= 3 && f(poly.points, poly.count, 0.0f);
}

template<class A, class B> bool collideCores(const A& a, const B& b, Contact& out)
{
    return withCore(a, [&](const vec2* pa, std::size_t na, float ra) {
        return withCore(b, [&](const vec2* pb, std::size_t nb, float rb) {
            return collideRounded(pa, na, ra, pb, nb, rb, out);
        });
    });
}

template<class A, class B> bool overlapCores(const A& a, const B& b)
{
    Contact unused;
    return collideCores(a, b, unused);
}

} // namespace

bool overlaps(const Capsule& a, const Capsule& b) { return overlapCores(a, b); }
bool overlaps(const Capsule& a, const Circle& b) { return overlapCores(a, b); }
bool overlaps(const Capsule& a, const Segment& b) { return overlapCores(a, b); }
bool overlaps(const Capsule& a, const AABB& b) { return overlapCores(a, b); }
bool overlaps(const Capsule& a, const ConvexPolygon& b) { return overlapCores(a, b); }

bool collide(const Circle& a, const Segment& b, Contact& out) { return collideCores(a, b, out); }
bool collide(const Segment& a, const Circle& b, Contact& out) { return collideCores(a, b, out); }
bool collide(const Capsule& a, const Capsule& b, Contact& out) { return collideCores(a, b, out); }
bool collide(const Capsule& a, const Circle& b, Contact& out) { return collideCores(a, b, out); }
bool collide(const Circle& a, const Capsule& b, Contact& out) { return collideCores(a, b, out); }
bool collide(const Capsule& a, const Segment& b, Contact& out) { return collideCores(a, b, out); }
bool collide(const Segment& a, const Capsule& b, Contact& out) { return collideCores(a, b, out); }
bool collide(const Capsule& a, const AABB& b, Contact& out) { return collideCores(a, b, out); }
bool collide(const AABB& a, const Capsule& b, Contact& out) { return collideCores(a, b, out); }
bool collide(const Capsule& a, const ConvexPolygon& b, Contact& out) { return collideCores(a, b, out); }
bool collide(const ConvexPolygon& a, const Capsule& b, Contact& out) { return collideCores(a, b, out); }

// ----------------------------------------------------------------------------
// Raycasts
// ----------------------------------------------------------------------------

bool raycast(const Ray& ray, const Segment& s, RayHit& out)
{
    const vec2 d = ray.direction;
    const vec2 e = s.b - s.a;
    const float denom = cross(d, e);
    if (std::fabs(denom) < kEps)
        return false; // parallel (collinear overlap is not reported)
    const vec2 w = s.a - ray.origin;
    const float t = cross(w, e) / denom;
    const float u = cross(w, d) / denom;
    if (t < 0.0f || t > ray.maxDistance || u < 0.0f || u > 1.0f)
        return false;
    vec2 n = math::normalize(math::perp(e));
    if (math::dot(n, d) > 0.0f)
        n = -n;
    out.distance = t;
    out.point = ray.origin + d * t;
    out.normal = n;
    return true;
}

bool raycast(const Ray& ray, const Circle& c, RayHit& out)
{
    if (math::length2(ray.direction) == 0.0f)
        return pointHit(ray, contains(c, ray.origin), out);

    const vec2 m = ray.origin - c.center;
    const float b = math::dot(m, ray.direction);
    const float k = math::dot(m, m) - c.radius * c.radius;
    if (k <= 0.0f) { // starts inside
        out.distance = 0.0f;
        out.point = ray.origin;
        out.normal = -ray.direction;
        return true;
    }
    if (b > 0.0f)
        return false; // outside and pointing away
    const float disc = b * b - k;
    if (disc < 0.0f)
        return false;
    const float t = -b - std::sqrt(disc);
    if (t > ray.maxDistance)
        return false;
    out.distance = t;
    out.point = ray.origin + ray.direction * t;
    out.normal = math::normalize(out.point - c.center);
    return true;
}

bool raycast(const Ray& ray, const AABB& box, RayHit& out)
{
    if (math::length2(ray.direction) == 0.0f)
        return pointHit(ray, contains(box, ray.origin), out);

    float t;
    vec2 n;
    if (!slab(ray.origin, ray.direction, box, ray.maxDistance, t, n))
        return false;
    out.distance = t;
    out.point = ray.origin + ray.direction * t;
    out.normal = math::length2(n) > 0.0f ? n : -ray.direction;
    return true;
}

bool raycast(const Ray& ray, const ConvexPolygon& poly, RayHit& out)
{
    if (poly.count < 3)
        return false;
    if (math::length2(ray.direction) == 0.0f)
        return pointHit(ray, contains(poly, ray.origin), out);

    // Cyrus-Beck clipping against each edge's outward half-plane.
    const vec2 inside = centroid(poly);
    float tEnter = 0.0f;
    float tLeave = ray.maxDistance;
    vec2 enterNormal(0.0f, 0.0f);
    for (std::size_t i = 0; i < poly.count; ++i) {
        const vec2 n = outwardNormal(poly, i, inside);
        if (math::length2(n) == 0.0f)
            continue;
        const float num = math::dot(n, poly[i] - ray.origin); // < 0: origin outside this edge
        const float den = math::dot(n, ray.direction);
        if (std::fabs(den) < kEps) {
            if (num < 0.0f)
                return false; // parallel and outside
            continue;
        }
        const float t = num / den;
        if (den < 0.0f) { // moving inward across this edge
            if (t > tEnter) {
                tEnter = t;
                enterNormal = n;
            }
        } else {
            tLeave = std::min(tLeave, t);
        }
        if (tEnter > tLeave)
            return false;
    }
    out.distance = tEnter;
    out.point = ray.origin + ray.direction * tEnter;
    out.normal = math::length2(enterNormal) > 0.0f ? enterNormal : -ray.direction;
    return true;
}

bool raycast(const Ray& ray, const Capsule& c, RayHit& out)
{
    const vec2 core[2] = { c.a, c.b };
    return raycastRounded(ray, core, 2, c.radius, out);
}

// ----------------------------------------------------------------------------
// Shape casts
// ----------------------------------------------------------------------------

namespace {

bool castRounded(const vec2* m, std::size_t nm, float rm, const vec2& translation,
                 const vec2* tgt, std::size_t nt, float rt, CastHit& out)
{
    Contact c;
    if (collideRounded(m, nm, rm, tgt, nt, rt, c)) {
        const bool still = math::length2(translation) == 0.0f;
        if (!still && math::dot(translation, c.normal) <= 0.0f)
            return false; // moving away from (or along) what it already touches
        out.t = 0.0f;
        out.normal = -c.normal;
        out.point = c.point;
        return true;
    }
    if (math::length2(translation) == 0.0f)
        return false;

    const float len = math::length(translation);
    RayHit h;
    bool hit;
    if (nm == 1) {
        hit = raycastRounded(Ray(m[0], translation, len), tgt, nt, rt + rm, h);
    } else {
        // Minkowski difference of the cores: the mover touches the target when
        // its offset enters this hull, rounded by both radii.
        std::vector<vec2> diff;
        diff.reserve(nt * nm);
        for (std::size_t i = 0; i < nt; ++i)
            for (std::size_t j = 0; j < nm; ++j)
                diff.push_back(tgt[i] - m[j]);
        std::vector<vec2> hull(diff.size());
        const std::size_t nh = convexHull(diff.data(), diff.size(), hull.data());
        hit = raycastRounded(Ray(vec2(0.0f, 0.0f), translation, len), hull.data(), nh, rt + rm, h);
    }
    if (!hit)
        return false;

    out.t = std::min(1.0f, h.distance / len);
    out.normal = h.normal;
    // The point: on the target's surface, in the middle of where the moved
    // mover faces it.
    const vec2 moved = translation * out.t;
    const vec2 at[2] = { m[0] + moved, nm > 1 ? m[1] + moved : m[0] + moved };
    vec2 pa, pb, pbMiddle;
    coreDistance2(at, nm, tgt, nt, pa, pb, pbMiddle);
    out.point = pbMiddle + out.normal * rt;
    return true;
}

template<class M, class T>
bool castCores(const M& mover, const vec2& translation, const T& target, CastHit& out)
{
    return withCore(mover, [&](const vec2* pm, std::size_t nm, float rm) {
        return withCore(target, [&](const vec2* pt, std::size_t nt, float rt) {
            return castRounded(pm, nm, rm, translation, pt, nt, rt, out);
        });
    });
}

} // namespace

bool cast(const Circle& m, const vec2& tr, const Circle& t, CastHit& out) { return castCores(m, tr, t, out); }
bool cast(const Circle& m, const vec2& tr, const AABB& t, CastHit& out) { return castCores(m, tr, t, out); }
bool cast(const Circle& m, const vec2& tr, const ConvexPolygon& t, CastHit& out) { return castCores(m, tr, t, out); }
bool cast(const Circle& m, const vec2& tr, const Segment& t, CastHit& out) { return castCores(m, tr, t, out); }
bool cast(const Circle& m, const vec2& tr, const Capsule& t, CastHit& out) { return castCores(m, tr, t, out); }
bool cast(const Capsule& m, const vec2& tr, const Circle& t, CastHit& out) { return castCores(m, tr, t, out); }
bool cast(const Capsule& m, const vec2& tr, const AABB& t, CastHit& out) { return castCores(m, tr, t, out); }
bool cast(const Capsule& m, const vec2& tr, const ConvexPolygon& t, CastHit& out) { return castCores(m, tr, t, out); }
bool cast(const Capsule& m, const vec2& tr, const Segment& t, CastHit& out) { return castCores(m, tr, t, out); }
bool cast(const Capsule& m, const vec2& tr, const Capsule& t, CastHit& out) { return castCores(m, tr, t, out); }

} // namespace collision
} // namespace aae
