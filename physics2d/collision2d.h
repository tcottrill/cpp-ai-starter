// SPDX-License-Identifier: MIT
// collision2d.h: 2D collision tests for a game engine, in namespace aae::collision.
//
// Shapes:   AABB (min/max box), Circle, Segment, Capsule (segment + radius),
//           ConvexPolygon (a view of points), OrientedBox (from makeOrientedBox),
//           Ray (origin, unit direction, max distance).
// Tests:    overlaps(a, b)            yes/no, every pair of shapes and points
//           collide(a, b, contact)    yes/no plus how to push them apart
//           raycast(ray, shape, hit)  first hit along a ray
//           cast(mover, move, target, hit)  first touch of a moving circle or capsule
//           closestPoint, boundsOf, convexHull  helpers for the above and broad phase
//
// Y direction: nothing in this file knows which way Y points. An AABB is stored
// as its smallest and largest corner, never "top-left" or "bottom-left", so every
// test gives the same answer in OpenGL style space (Y up, origin bottom-left) and
// in Vulkan / window style space (Y down, origin top-left). Build boxes with
// coords2d.h when you start from a corner and a size, and convert points between
// spaces with the helpers there.
//
// Polygons must be convex, with 3 or more points; every test returns false for
// a polygon with fewer (use Segment for a line). Either winding works, so a
// polygon keeps working after its points are mirrored into the other Y direction.
//
// Contact normal convention: Contact::normal is a unit vector pointing from
// shape A toward shape B. Move B by normal * depth, or A by -normal * depth
// (or each by half), and they stop overlapping.
//
// Plain C++17, standard library only. Uses aae::math::vec2 from MathUtils.h.

#pragma once

#include "fp_strict.h"

#include <cstddef>
#include <vector>

#include "MathUtils.h"

namespace aae {
namespace collision {

using vec2 = aae::math::vec2;

// ----------------------------------------------------------------------------
// Shapes
// ----------------------------------------------------------------------------

// Axis-aligned box as its smallest and largest corners. The two-corner
// constructor sorts the corners, so any two opposite corners in any order give
// a valid box (a negative width or height from a flipped space is fine).
struct AABB {
    vec2 min;
    vec2 max;

    AABB() = default;
    AABB(const vec2& cornerA, const vec2& cornerB)
        : min(math::min(cornerA, cornerB)), max(math::max(cornerA, cornerB)) {}

    static AABB fromCenter(const vec2& center, const vec2& halfSize)
    {
        return AABB(center - halfSize, center + halfSize);
    }
    // corner + size, where size may be negative on either axis.
    static AABB fromCornerSize(const vec2& corner, const vec2& size)
    {
        return AABB(corner, corner + size);
    }

    vec2 center() const { return (min + max) * 0.5f; }
    vec2 size() const { return max - min; }
    vec2 halfSize() const { return (max - min) * 0.5f; }
    float width() const { return max.x - min.x; }
    float height() const { return max.y - min.y; }
};

struct Circle {
    vec2 center;
    float radius = 0.0f;

    Circle() = default;
    Circle(const vec2& c, float r) : center(c), radius(r) {}
    Circle(float x, float y, float r) : center(x, y), radius(r) {}
};

struct Segment {
    vec2 a;
    vec2 b;

    Segment() = default;
    Segment(const vec2& a_, const vec2& b_) : a(a_), b(b_) {}
    Segment(float x1, float y1, float x2, float y2) : a(x1, y1), b(x2, y2) {}
};

// A non-owning view of a convex polygon's points (either winding). The points
// must outlive the view. Builds from a std::vector, a C array or pointer+count.
struct ConvexPolygon {
    const vec2* points = nullptr;
    std::size_t count = 0;

    ConvexPolygon() = default;
    ConvexPolygon(const vec2* p, std::size_t n) : points(p), count(n) {}
    ConvexPolygon(const std::vector<vec2>& v) : points(v.data()), count(v.size()) {}
    template<std::size_t N>
    ConvexPolygon(const vec2 (&a)[N]) : points(a), count(N) {}

    const vec2& operator[](std::size_t i) const { return points[i]; }
};

// A segment with a radius: every point within `radius` of the segment a-b.
// For lasers, beams, arrows. a == b makes it a circle.
struct Capsule {
    vec2 a;
    vec2 b;
    float radius = 0.0f;

    Capsule() = default;
    Capsule(const vec2& a_, const vec2& b_, float r) : a(a_), b(b_), radius(r) {}
    Capsule(float x1, float y1, float x2, float y2, float r) : a(x1, y1), b(x2, y2), radius(r) {}
};

// A rotated rectangle's 4 corners, from makeOrientedBox(). It converts to a
// ConvexPolygon, so it works in every polygon function; a ConvexPolygon made
// from it is a view, so keep the OrientedBox alive while the view is used.
struct OrientedBox {
    vec2 points[4];

    operator ConvexPolygon() const { return ConvexPolygon(points); }
};

// A ray from origin along direction, up to maxDistance. The constructor
// normalizes direction, so RayHit::distance is in world units.
struct Ray {
    vec2 origin;
    vec2 direction;   // unit length (zero if the input had no direction)
    float maxDistance = 0.0f;

    Ray() = default;
    Ray(const vec2& o, const vec2& dir, float maxDist)
        : origin(o), direction(math::normalize(dir)), maxDistance(maxDist) {}

    // The ray from a to b, with maxDistance = |b - a|.
    static Ray fromPoints(const vec2& a, const vec2& b)
    {
        return Ray(a, b - a, math::length(b - a));
    }
};

// ----------------------------------------------------------------------------
// Results
// ----------------------------------------------------------------------------

struct Contact {
    vec2 normal;        // unit, from A toward B
    float depth = 0.0f; // overlap along normal, >= 0
    vec2 point;         // a point in the overlap (approximate for polygons)
};

// A shape cast's first touch. t is the fraction of the translation (0..1)
// moved before touching; point is on the target's surface; normal is the
// target's surface normal facing the mover.
struct CastHit {
    float t = 0.0f;
    vec2 point;
    vec2 normal;
};

struct RayHit {
    float distance = 0.0f; // along the ray, 0 when the ray starts inside
    vec2 point;
    vec2 normal;           // surface normal facing the ray (-direction when starting inside)
};

// ----------------------------------------------------------------------------
// Helpers
// ----------------------------------------------------------------------------

float cross(const vec2& a, const vec2& b); // z of the 3D cross product

vec2 closestPoint(const AABB& box, const vec2& p);
vec2 closestPoint(const Segment& s, const vec2& p);
vec2 closestPoint(const Circle& c, const vec2& p);       // on the circle's edge
vec2 closestPointOnEdge(const ConvexPolygon& poly, const vec2& p); // on the outline
vec2 closestPoint(const Capsule& c, const vec2& p);      // on the capsule's edge

float distance(const Segment& s, const vec2& p);

AABB boundsOf(const Circle& c);
AABB boundsOf(const Segment& s);
AABB boundsOf(const ConvexPolygon& poly); // empty polygon gives a zero box at (0,0)
AABB boundsOf(const Capsule& c);

// Convex hull of n points into out (room for n points), counter-clockwise in
// Y-up, starting from the lowest x (then lowest y). Repeated and collinear
// points are dropped, so points with no area give 1 or 2; NaN and infinite
// points are left out. Returns the count (never more than n).
std::size_t convexHull(const vec2* in, std::size_t n, vec2* out);

// A rectangle of half-size halfSize turned by angle radians about its centre:
// counter-clockwise in Y-up, so clockwise on a Y-down screen. Corners in the
// order (-hx,-hy), (hx,-hy), (hx,hy), (-hx,hy), each rotated.
OrientedBox makeOrientedBox(const vec2& center, const vec2& halfSize, float angle);

// The 4 corners of a box, counter-clockwise in a Y-up space.
void corners(const AABB& box, vec2 out[4]);

// ----------------------------------------------------------------------------
// Point containment (edges count as inside)
// ----------------------------------------------------------------------------

bool contains(const AABB& box, const vec2& p);
bool contains(const Circle& c, const vec2& p);
bool contains(const ConvexPolygon& poly, const vec2& p); // false for fewer than 3 points
bool contains(const Capsule& c, const vec2& p);

// p lies on s, within tolerance world units of it.
bool onSegment(const Segment& s, const vec2& p, float tolerance = 1e-4f);

// ----------------------------------------------------------------------------
// Overlap tests (touching counts as overlapping)
// ----------------------------------------------------------------------------

bool overlaps(const AABB& a, const AABB& b);
bool overlaps(const Circle& a, const Circle& b);
bool overlaps(const Circle& c, const AABB& box);
bool overlaps(const Segment& a, const Segment& b);
bool overlaps(const Segment& s, const Circle& c);
bool overlaps(const Segment& s, const AABB& box);
bool overlaps(const Segment& s, const ConvexPolygon& poly);
bool overlaps(const ConvexPolygon& a, const ConvexPolygon& b);
bool overlaps(const AABB& box, const ConvexPolygon& poly);
bool overlaps(const Circle& c, const ConvexPolygon& poly);

// Reversed argument orders.
inline bool overlaps(const AABB& box, const Circle& c) { return overlaps(c, box); }
inline bool overlaps(const Circle& c, const Segment& s) { return overlaps(s, c); }
inline bool overlaps(const AABB& box, const Segment& s) { return overlaps(s, box); }
inline bool overlaps(const ConvexPolygon& poly, const Segment& s) { return overlaps(s, poly); }
inline bool overlaps(const ConvexPolygon& poly, const AABB& box) { return overlaps(box, poly); }
inline bool overlaps(const ConvexPolygon& poly, const Circle& c) { return overlaps(c, poly); }

// Capsules against every shape, either order.
bool overlaps(const Capsule& a, const Capsule& b);
bool overlaps(const Capsule& a, const Circle& b);
bool overlaps(const Capsule& a, const Segment& b);
bool overlaps(const Capsule& a, const AABB& b);
bool overlaps(const Capsule& a, const ConvexPolygon& b);
inline bool overlaps(const Circle& a, const Capsule& b) { return overlaps(b, a); }
inline bool overlaps(const Segment& a, const Capsule& b) { return overlaps(b, a); }
inline bool overlaps(const AABB& a, const Capsule& b) { return overlaps(b, a); }
inline bool overlaps(const ConvexPolygon& a, const Capsule& b) { return overlaps(b, a); }

// ----------------------------------------------------------------------------
// Contact tests: true and fill `out` when the shapes overlap.
// ----------------------------------------------------------------------------

bool collide(const Circle& a, const Circle& b, Contact& out);
bool collide(const AABB& a, const AABB& b, Contact& out);
bool collide(const Circle& a, const AABB& b, Contact& out);
bool collide(const AABB& a, const Circle& b, Contact& out);
bool collide(const ConvexPolygon& a, const ConvexPolygon& b, Contact& out);
bool collide(const Circle& a, const ConvexPolygon& b, Contact& out);
bool collide(const ConvexPolygon& a, const Circle& b, Contact& out);
bool collide(const AABB& a, const ConvexPolygon& b, Contact& out);
bool collide(const ConvexPolygon& a, const AABB& b, Contact& out);
bool collide(const Circle& a, const Segment& b, Contact& out);
bool collide(const Segment& a, const Circle& b, Contact& out);
bool collide(const Capsule& a, const Capsule& b, Contact& out);
bool collide(const Capsule& a, const Circle& b, Contact& out);
bool collide(const Circle& a, const Capsule& b, Contact& out);
bool collide(const Capsule& a, const Segment& b, Contact& out);
bool collide(const Segment& a, const Capsule& b, Contact& out);
bool collide(const Capsule& a, const AABB& b, Contact& out);
bool collide(const AABB& a, const Capsule& b, Contact& out);
bool collide(const Capsule& a, const ConvexPolygon& b, Contact& out);
bool collide(const ConvexPolygon& a, const Capsule& b, Contact& out);

// ----------------------------------------------------------------------------
// Raycasts: true and fill `out` with the nearest hit within ray.maxDistance.
// A ray that starts inside a solid shape hits at distance 0.
// ----------------------------------------------------------------------------

bool raycast(const Ray& ray, const Segment& s, RayHit& out);
bool raycast(const Ray& ray, const Circle& c, RayHit& out);
bool raycast(const Ray& ray, const AABB& box, RayHit& out);
bool raycast(const Ray& ray, const ConvexPolygon& poly, RayHit& out);
bool raycast(const Ray& ray, const Capsule& c, RayHit& out);

// ----------------------------------------------------------------------------
// Shape casts: move `mover` by `translation` (no rotation) and find the first
// touch with `target`. Exact, no iteration.
//   - Starting overlapped: a hit at t = 0 when the translation goes into the
//     target (or is zero); no hit when it moves away or along the surface, so
//     an object resting on or sliding along a surface is not stuck to it.
//   - The point is on the target's surface, in the middle of where the two
//     touch (a capsule landing flat gets the middle of the shared stretch).
// ----------------------------------------------------------------------------

bool cast(const Circle& mover, const vec2& translation, const Circle& target, CastHit& out);
bool cast(const Circle& mover, const vec2& translation, const AABB& target, CastHit& out);
bool cast(const Circle& mover, const vec2& translation, const ConvexPolygon& target, CastHit& out);
bool cast(const Circle& mover, const vec2& translation, const Segment& target, CastHit& out);
bool cast(const Circle& mover, const vec2& translation, const Capsule& target, CastHit& out);
bool cast(const Capsule& mover, const vec2& translation, const Circle& target, CastHit& out);
bool cast(const Capsule& mover, const vec2& translation, const AABB& target, CastHit& out);
bool cast(const Capsule& mover, const vec2& translation, const ConvexPolygon& target, CastHit& out);
bool cast(const Capsule& mover, const vec2& translation, const Segment& target, CastHit& out);
bool cast(const Capsule& mover, const vec2& translation, const Capsule& target, CastHit& out);

} // namespace collision
} // namespace aae
