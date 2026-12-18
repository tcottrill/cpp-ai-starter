// SPDX-License-Identifier: MIT
// Tests for collision2d.h and coords2d.h.
// Every scene is written in Y-up (OpenGL) coordinates, then mirrored into
// Y-down (Vulkan / window) coordinates and checked again: the yes/no answers
// must match and normals must come out mirrored.

#include "../collision2d.h"
#include "../coords2d.h"
#include "microtest.h"

#include <vector>

namespace tests {
using namespace aae::collision;

static const float H = 600.0f; // height of the space used for mirroring

static std::vector<vec2> flipped(std::vector<vec2> pts)
{
    flipYInPlace(pts, H);
    return pts;
}

// --- shapes in both spaces ---------------------------------------------------

static void testBoxes()
{
    const AABB a(vec2(0, 0), vec2(10, 10));
    const AABB b(vec2(8, 2), vec2(20, 6));
    const AABB far(vec2(11, 0), vec2(20, 10));
    CHECK(overlaps(a, b));
    CHECK(!overlaps(a, far));
    CHECK(overlaps(a, AABB(vec2(10, 0), vec2(20, 10)))); // touching edges

    Contact c;
    CHECK(collide(a, b, c));
    CHECK(near(c.normal, vec2(1, 0)) && near(c.depth, 2.0f));

    // Same scene in Y-down space.
    const AABB fa = flipY(a, H), fb = flipY(b, H);
    CHECK(fa.min.y < fa.max.y); // re-sorted, no negative height
    CHECK(overlaps(fa, fb) && !overlaps(fa, flipY(far, H)));
    Contact fc;
    CHECK(collide(fa, fb, fc));
    CHECK(near(fc.normal, flipDirectionY(c.normal)) && near(fc.depth, c.depth));

    // Vertical push-out mirrors.
    const AABB up(vec2(2, 9), vec2(6, 20));
    CHECK(collide(a, up, c) && near(c.normal, vec2(0, 1)) && near(c.depth, 1.0f));
    CHECK(collide(fa, flipY(up, H), fc) && near(fc.normal, vec2(0, -1)) && near(fc.depth, 1.0f));

    // Negative size is fine.
    const AABB neg = AABB::fromCornerSize(vec2(10, 10), vec2(-10, -10));
    CHECK(near(neg.min, vec2(0, 0)) && near(neg.max, vec2(10, 10)));
}

static void testCircles()
{
    const Circle a(0, 0, 5), b(8, 0, 4), far(20, 0, 4);
    CHECK(overlaps(a, b) && !overlaps(a, far));
    Contact c;
    CHECK(collide(a, b, c) && near(c.normal, vec2(1, 0)) && near(c.depth, 1.0f));

    const Circle d(0, 8, 4);
    CHECK(collide(a, d, c) && near(c.normal, vec2(0, 1)));
    CHECK(collide(flipY(a, H), flipY(d, H), c) && near(c.normal, vec2(0, -1)));

    CHECK(collide(a, Circle(0, 0, 1), c) && near(c.depth, 6.0f)); // same centre
}

static void testCircleBox()
{
    const AABB box(vec2(0, 0), vec2(10, 10));
    CHECK(overlaps(Circle(12, 5, 2.5f), box));
    CHECK(!overlaps(Circle(13, 13, 3), box)); // near the corner but outside
    CHECK(overlaps(Circle(12, 12, 3), box));

    Contact c;
    CHECK(collide(Circle(12, 5, 3), box, c) && near(c.normal, vec2(-1, 0)) && near(c.depth, 1.0f));
    CHECK(collide(box, Circle(12, 5, 3), c) && near(c.normal, vec2(1, 0)));

    // Centre inside, nearest the top face (Y-up): circle leaves upward, box moves down.
    CHECK(collide(Circle(5, 9, 1), box, c) && near(c.normal, vec2(0, -1)) && near(c.depth, 2.0f));
    CHECK(collide(flipY(Circle(5, 9, 1), H), flipY(box, H), c) && near(c.normal, vec2(0, 1)));
}

static void testSegments()
{
    CHECK(overlaps(Segment(0, 0, 10, 10), Segment(0, 10, 10, 0)));
    CHECK(!overlaps(Segment(0, 0, 10, 0), Segment(0, 1, 10, 1)));
    CHECK(overlaps(Segment(0, 0, 10, 0), Segment(10, 0, 20, 5)));  // shared end
    CHECK(overlaps(Segment(0, 0, 10, 0), Segment(5, 0, 15, 0)));   // collinear overlap
    CHECK(!overlaps(Segment(0, 0, 10, 0), Segment(11, 0, 15, 0))); // collinear apart

    const AABB box(vec2(0, 0), vec2(10, 10));
    CHECK(overlaps(Segment(-5, 5, 15, 5), box));                    // straight through
    CHECK(overlaps(Segment(2, 2, 3, 3), box));                      // fully inside
    CHECK(!overlaps(Segment(-5, 12, 15, 12), box));
    CHECK(overlaps(flipY(Segment(-5, 5, 15, 5), H), flipY(box, H)));

    CHECK(overlaps(Segment(-10, 0, 10, 0), Circle(0, 3, 3)));
    CHECK(!overlaps(Segment(-10, 0, 10, 0), Circle(0, 3.5f, 3)));
    CHECK(!overlaps(Segment(-10, 0, -5, 0), Circle(0, 0, 3)));      // beyond the end

    CHECK(onSegment(Segment(0, 0, 10, 0), vec2(5, 0)));
    CHECK(!onSegment(Segment(0, 0, 10, 0), vec2(11, 0)));
    CHECK(onSegment(Segment(0, 0, 1000, 0), vec2(500.0f, 0.05f), 0.1f));
}

static void testPolygons()
{
    // Triangle and square, counter-clockwise in Y-up.
    const std::vector<vec2> tri = { vec2(0, 0), vec2(10, 0), vec2(5, 10) };
    const std::vector<vec2> sq = { vec2(4, 4), vec2(14, 4), vec2(14, 14), vec2(4, 14) };
    const std::vector<vec2> farSq = { vec2(20, 20), vec2(30, 20), vec2(30, 30), vec2(20, 30) };
    // Clockwise copy: winding must not matter.
    const std::vector<vec2> triCW = { vec2(0, 0), vec2(5, 10), vec2(10, 0) };

    CHECK(contains(ConvexPolygon(tri), vec2(5, 3)));
    CHECK(!contains(ConvexPolygon(tri), vec2(0, 9)));
    CHECK(contains(ConvexPolygon(triCW), vec2(5, 3)));
    CHECK(contains(ConvexPolygon(flipped(tri)), flipY(vec2(5, 3), H)));

    CHECK(overlaps(ConvexPolygon(tri), ConvexPolygon(sq)));
    CHECK(!overlaps(ConvexPolygon(tri), ConvexPolygon(farSq)));
    CHECK(overlaps(ConvexPolygon(triCW), ConvexPolygon(sq)));
    CHECK(overlaps(ConvexPolygon(flipped(tri)), ConvexPolygon(flipped(sq))));
    CHECK(!overlaps(ConvexPolygon(flipped(tri)), ConvexPolygon(flipped(farSq))));

    // Square vs square, overlap 1 along x.
    const std::vector<vec2> sqA = { vec2(0, 0), vec2(10, 0), vec2(10, 10), vec2(0, 10) };
    const std::vector<vec2> sqB = { vec2(9, 2), vec2(19, 2), vec2(19, 8), vec2(9, 8) };
    Contact c;
    CHECK(collide(ConvexPolygon(sqA), ConvexPolygon(sqB), c));
    CHECK(near(c.normal, vec2(1, 0)) && near(c.depth, 1.0f));

    // Square vs square, overlap 1 along y; mirrored normal in Y-down.
    const std::vector<vec2> sqC = { vec2(2, 9), vec2(8, 9), vec2(8, 19), vec2(2, 19) };
    CHECK(collide(ConvexPolygon(sqA), ConvexPolygon(sqC), c) && near(c.normal, vec2(0, 1)) && near(c.depth, 1.0f));
    CHECK(collide(ConvexPolygon(flipped(sqA)), ConvexPolygon(flipped(sqC)), c) && near(c.normal, vec2(0, -1)));

    // Box and segment against polygons.
    CHECK(overlaps(AABB(vec2(8, 8), vec2(9, 9)), ConvexPolygon(sq)));
    CHECK(!overlaps(AABB(vec2(0, 8), vec2(1, 9)), ConvexPolygon(tri)));
    CHECK(overlaps(Segment(-5, 5, 20, 5), ConvexPolygon(tri)));
    CHECK(!overlaps(Segment(-5, 11, 20, 11), ConvexPolygon(tri)));

    // Circle vs polygon, outside and inside.
    CHECK(collide(Circle(-2, 5, 3), ConvexPolygon(sqA), c) && near(c.normal, vec2(1, 0)) && near(c.depth, 1.0f));
    CHECK(collide(Circle(1, 5, 2), ConvexPolygon(sqA), c) && near(c.normal, vec2(1, 0)) && near(c.depth, 3.0f));
    CHECK(collide(ConvexPolygon(sqA), Circle(-2, 5, 3), c) && near(c.normal, vec2(-1, 0)));
    CHECK(!overlaps(Circle(-4, 5, 3), ConvexPolygon(sqA)));
    CHECK(overlaps(Circle(5, 5, 1), ConvexPolygon(sqA)));            // fully inside

    const AABB bb = boundsOf(ConvexPolygon(tri));
    CHECK(near(bb.min, vec2(0, 0)) && near(bb.max, vec2(10, 10)));
}

static void testRaycasts()
{
    RayHit h;
    const AABB box(vec2(10, -5), vec2(20, 5));
    CHECK(raycast(Ray(vec2(0, 0), vec2(1, 0), 100), box, h));
    CHECK(near(h.distance, 10.0f) && near(h.normal, vec2(-1, 0)));
    CHECK(!raycast(Ray(vec2(0, 0), vec2(1, 0), 5), box, h));     // too short
    CHECK(!raycast(Ray(vec2(0, 0), vec2(-1, 0), 100), box, h));  // wrong way
    CHECK(raycast(Ray(vec2(15, 0), vec2(1, 0), 100), box, h) && near(h.distance, 0.0f)); // inside

    // Downward ray in Y-up hits the top face; mirrored it hits the bottom face.
    CHECK(raycast(Ray(vec2(15, 50), vec2(0, -1), 100), box, h) && near(h.distance, 45.0f) && near(h.normal, vec2(0, 1)));
    CHECK(raycast(flipY(Ray(vec2(15, 50), vec2(0, -1), 100), H), flipY(box, H), h)
          && near(h.distance, 45.0f) && near(h.normal, vec2(0, -1)));

    CHECK(raycast(Ray(vec2(0, 0), vec2(1, 0), 100), Circle(20, 0, 5), h));
    CHECK(near(h.distance, 15.0f) && near(h.normal, vec2(-1, 0)));
    CHECK(!raycast(Ray(vec2(0, 10), vec2(1, 0), 100), Circle(20, 0, 5), h));

    CHECK(raycast(Ray(vec2(0, 0), vec2(1, 0), 100), Segment(5, -1, 5, 1), h));
    CHECK(near(h.distance, 5.0f) && near(h.normal, vec2(-1, 0)));
    CHECK(!raycast(Ray(vec2(0, 0), vec2(1, 0), 100), Segment(5, 1, 5, 2), h));

    const std::vector<vec2> tri = { vec2(10, -5), vec2(20, 0), vec2(10, 5) };
    CHECK(raycast(Ray(vec2(0, 0), vec2(1, 0), 100), ConvexPolygon(tri), h));
    CHECK(near(h.distance, 10.0f) && near(h.normal, vec2(-1, 0)));
    // The same triangle stored flipped, flipped back: still hit the same way.
    CHECK(raycast(Ray(vec2(0, 0), vec2(1, 0), 100), ConvexPolygon(flipped(flipped(tri))), h) && near(h.distance, 10.0f));
    CHECK(!raycast(Ray(vec2(0, 10), vec2(1, 0), 100), ConvexPolygon(tri), h));

    // Diagonal ray, distance in world units.
    CHECK(raycast(Ray::fromPoints(vec2(0, 0), vec2(30, 30)), AABB(vec2(10, 10), vec2(20, 20)), h));
    CHECK(near(h.distance, std::sqrt(200.0f)));
}

static void testCoords()
{
    // Same box described from each convention.
    const AABB up = rectFromBottomLeft(10, 20, 30, 40, YAxis::Up);      // Y-up: min (10,20)
    const AABB down = rectFromTopLeft(10, H - 60, 30, 40, YAxis::Down); // the same box seen Y-down
    CHECK(near(flipY(up, H).min, down.min) && near(flipY(up, H).max, down.max));
    CHECK(near(rectFromTopLeft(10, 60, 30, 40, YAxis::Up).min, vec2(10, 20)));
    CHECK(near(topLeft(up, YAxis::Up), vec2(10, 60)));
    CHECK(near(bottomLeft(down, YAxis::Down), vec2(10.0f, H - 20.0f)));

    CHECK(near(convert(vec2(5, 100), YAxis::Down, YAxis::Up, H), vec2(5, 500)));
    CHECK(near(convert(vec2(5, 100), YAxis::Up, YAxis::Up, H), vec2(5, 100)));

    // Window top-left corner is NDC y=+1 in OpenGL and y=-1 in Vulkan.
    CHECK(near(windowToNdcGL(vec2(0, 0), 800, 600), vec2(-1, 1)));
    CHECK(near(windowToNdcVulkan(vec2(0, 0), 800, 600), vec2(-1, -1)));
    CHECK(near(windowToNdcGL(vec2(400, 300), 800, 600), vec2(0, 0)));
    CHECK(near(ndcGLToWindow(windowToNdcGL(vec2(123, 456), 800, 600), 800, 600), vec2(123, 456)));
    CHECK(near(ndcVulkanToWindow(windowToNdcVulkan(vec2(123, 456), 800, 600), 800, 600), vec2(123, 456)));

    // Mouse at the window's top-left maps to the world's visual top-left.
    const AABB view(vec2(0, 0), vec2(800, 600));
    CHECK(near(windowToWorld(vec2(0, 0), 800, 600, view, YAxis::Up), vec2(0, 600)));
    CHECK(near(windowToWorld(vec2(0, 0), 800, 600, view, YAxis::Down), vec2(0, 0)));
    CHECK(near(windowToWorld(vec2(800, 600), 800, 600, view, YAxis::Up), vec2(800, 0)));
}

// A ConvexPolygon needs 3 or more points; with fewer, every test returns false
// (as contains and raycast already did) instead of reporting a hit.
static void testDegeneratePolygons()
{
    const vec2 pointA[1] = { vec2(0, 0) };
    const vec2 pointB[1] = { vec2(500, 500) };
    const vec2 seg[2] = { vec2(5, 0), vec2(6, 0) };
    const std::vector<vec2> sq = { vec2(0, 0), vec2(10, 0), vec2(10, 10), vec2(0, 10) };
    Contact c;

    CHECK(!overlaps(ConvexPolygon(pointA), ConvexPolygon(pointB)));
    CHECK(!collide(ConvexPolygon(pointA), ConvexPolygon(pointB), c));
    CHECK(!overlaps(Segment(0, 0, 1, 0), ConvexPolygon(seg)));        // collinear, apart
    CHECK(!overlaps(ConvexPolygon(seg), ConvexPolygon(sq)));
    CHECK(!collide(ConvexPolygon(seg), ConvexPolygon(sq), c));
    CHECK(!overlaps(Circle(5, 0, 2), ConvexPolygon(seg)));
    CHECK(!collide(Circle(5, 0, 2), ConvexPolygon(seg), c));
    CHECK(!overlaps(AABB(vec2(4, -1), vec2(7, 1)), ConvexPolygon(seg)));
    CHECK(!collide(AABB(vec2(4, -1), vec2(7, 1)), ConvexPolygon(seg), c));

    // Segments against real polygons still work.
    CHECK(overlaps(Segment(-5, 5, 15, 5), ConvexPolygon(sq)));
    CHECK(!overlaps(Segment(-5, 15, 15, 15), ConvexPolygon(sq)));
    CHECK(overlaps(Segment(2, 2, 3, 3), ConvexPolygon(sq)));         // fully inside
}

// --- milestone 2: capsules, hulls, oriented boxes, casts ---------------------
// Each scene runs twice: m == 0 in Y-up, m == 1 mirrored into Y-down, where
// P() mirrors points and N() mirrors directions (normals).

static const float kHalfPi = 1.57079633f;
static const float kTol = 1e-3f; // mirrored coordinates sit near y = 600

#define MIRRORED for (int m = 0; m < 2; ++m)
#define P(x, y) (m ? vec2(float(x), H - float(y)) : vec2(float(x), float(y)))
#define N(x, y) (m ? vec2(float(x), -float(y)) : vec2(float(x), float(y)))

static void testCapsuleBasics()
{
    MIRRORED {
        const Capsule cap(P(0, -1), P(0, 1), 0.5f);
        RayHit h;
        CHECK(raycast(Ray(P(-5, 0), N(1, 0), 100), cap, h));
        CHECK(near(h.distance, 4.5f, kTol) && near(h.point, P(-0.5f, 0), kTol) && near(h.normal, N(-1, 0), kTol));
        CHECK(raycast(Ray(P(-5, 1.3f), N(1, 0), 100), cap, h));
        CHECK(near(h.distance, 4.6f, kTol) && near(h.normal, N(-0.8f, 0.6f), kTol));
        CHECK(!raycast(Ray(P(-5, 2), N(1, 0), 100), cap, h));
        CHECK(!raycast(Ray(P(-5, 0), N(1, 0), 4), cap, h));            // too short
        CHECK(raycast(Ray(P(0, 0.2f), N(1, 0), 100), cap, h));         // starts inside
        CHECK(near(h.distance, 0.0f) && near(h.normal, N(-1, 0)));

        const Capsule c2(P(0, 0), P(4, 1), 1);
        const AABB b = boundsOf(c2);
        CHECK(near(b.min, aae::math::min(P(-1, -1), P(5, 2)), kTol) && near(b.max, aae::math::max(P(-1, -1), P(5, 2)), kTol));
        CHECK(contains(c2, P(2, 1.4f)) && !contains(c2, P(2, 2.6f)));
        CHECK(near(closestPoint(Capsule(P(0, 0), P(4, 0), 1), P(2, 3)), P(2, 1), kTol));

        // A zero-length capsule is a circle.
        const Capsule dot(P(1, 1), P(1, 1), 2);
        const Circle circ(P(1, 1), 2);
        const Ray rays[3] = { Ray(P(-5, 1), N(1, 0), 100), Ray(P(-5, 2.5f), N(1, 0), 100),
                              Ray(P(1, 10), N(0.6f, -0.8f), 100) };
        for (const Ray& r : rays) {
            RayHit hc, hd;
            const bool a = raycast(r, circ, hc);
            CHECK(a == raycast(r, dot, hd));
            CHECK(!a || (near(hc.distance, hd.distance, kTol) && near(hc.normal, hd.normal, kTol)));
        }
    }
}

static bool isCcw(const vec2* p, std::size_t n)
{
    for (std::size_t i = 0; i < n; ++i)
        if (cross(p[(i + 1) % n] - p[i], p[(i + 2) % n] - p[(i + 1) % n]) <= 0.0f)
            return false;
    return true;
}

static bool hasPoint(const vec2* p, std::size_t n, const vec2& q)
{
    for (std::size_t i = 0; i < n; ++i)
        if (near(p[i], q))
            return true;
    return false;
}

static void testConvexHull()
{
    const vec2 in[7] = { vec2(0, 0), vec2(2, 0), vec2(1, 0), vec2(2, 2), vec2(0, 2), vec2(1, 1), vec2(2, 2) };
    vec2 out[7];
    const std::size_t n = convexHull(in, 7, out);
    CHECK(n == 4);
    CHECK(n == 4 && isCcw(out, n));
    CHECK(hasPoint(out, n, vec2(0, 0)) && hasPoint(out, n, vec2(2, 0)) &&
          hasPoint(out, n, vec2(2, 2)) && hasPoint(out, n, vec2(0, 2)));

    const vec2 line[3] = { vec2(0, 0), vec2(1, 1), vec2(2, 2) };
    CHECK(convexHull(line, 3, out) == 2);
    CHECK(hasPoint(out, 2, vec2(0, 0)) && hasPoint(out, 2, vec2(2, 2)));

    const vec2 same[3] = { vec2(3, 4), vec2(3, 4), vec2(3, 4) };
    CHECK(convexHull(same, 3, out) == 1 && near(out[0], vec2(3, 4)));

    // Clockwise input comes out counter-clockwise.
    const vec2 cw[4] = { vec2(0, 0), vec2(0, 1), vec2(1, 1), vec2(1, 0) };
    CHECK(convexHull(cw, 4, out) == 4 && isCcw(out, 4));
}

static void testOrientedBox()
{
    MIRRORED {
        const OrientedBox box = makeOrientedBox(P(1, 2), vec2(2, 1), m ? -kHalfPi : kHalfPi);
        // Y-up order is exact; mirrored, the same corners in another order
        // (corner 0 is the local (-hx, -hy) corner in each space).
        if (m == 0)
            CHECK(near(box.points[0], P(2, 0), 1e-4f) && near(box.points[1], P(2, 4), 1e-4f) &&
                  near(box.points[2], P(0, 4), 1e-4f) && near(box.points[3], P(0, 0), 1e-4f));
        CHECK(hasPoint(box.points, 4, P(2, 0)) && hasPoint(box.points, 4, P(2, 4)) &&
              hasPoint(box.points, 4, P(0, 4)) && hasPoint(box.points, 4, P(0, 0)));
        CHECK(overlaps(box, Circle(P(1, 3.5f), 0.2f)));
        CHECK(!overlaps(box, Circle(P(2.5f, 2), 0.2f)));
        CHECK(contains(box, P(1.9f, 3.9f)));
    }
    const OrientedBox flat = makeOrientedBox(vec2(0, 0), vec2(2, 1), 0.0f);
    CHECK(near(flat.points[0], vec2(-2, -1)) && near(flat.points[2], vec2(2, 1)));
    CHECK(isCcw(flat.points, 4));
}

static void testCapsuleOverlaps()
{
    MIRRORED {
        const Capsule cap(P(0, 0), P(4, 0), 1);
        CHECK(overlaps(cap, Circle(P(2, 1.9f), 1)) && !overlaps(cap, Circle(P(2, 2.1f), 1)));
        CHECK(overlaps(Circle(P(2, 1.9f), 1), cap));
        CHECK(overlaps(cap, Capsule(P(6.5f, -3), P(6.5f, 3), 1)) == false);
        CHECK(overlaps(cap, Capsule(P(5.5f, -3), P(5.5f, 3), 1)));
        CHECK(overlaps(cap, Segment(P(2, 3), P(2, 0.9f))) && !overlaps(cap, Segment(P(2, 3), P(2, 1.1f))));
        CHECK(overlaps(cap, AABB(P(4.5f, -1), P(6, 1))) && !overlaps(cap, AABB(P(5.5f, -1), P(6, 1))));
        const std::vector<vec2> tri = { P(6, -1), P(8, -1), P(7, 1) };
        CHECK(!overlaps(cap, ConvexPolygon(tri)));
        const std::vector<vec2> tri2 = { P(4.5f, -1), P(8, -1), P(4.5f, 1) };
        CHECK(overlaps(cap, ConvexPolygon(tri2)) && overlaps(ConvexPolygon(tri2), cap));
        // Core inside a box, far from its edges.
        CHECK(overlaps(Capsule(P(1, 1), P(2, 2), 0.1f), AABB(P(0, 0), P(10, 10))));
    }
}

// collide(a, b) and collide(b, a) give the same depth and opposite normals.
template<class A, class B>
static bool symmetric(const A& a, const B& b, const vec2& normal, float depth)
{
    Contact ab, ba;
    return collide(a, b, ab) && collide(b, a, ba) && near(ab.normal, normal, kTol) &&
           near(ab.depth, depth, kTol) && near(ba.normal, -normal, kTol) && near(ba.depth, depth, kTol);
}

static void testCapsuleContacts()
{
    MIRRORED {
        const Capsule cap(P(0, 0), P(4, 0), 1);
        Contact c;
        CHECK(collide(cap, Circle(P(2, 1.5f), 1), c));
        CHECK(near(c.normal, N(0, 1), kTol) && near(c.depth, 0.5f, kTol) && near(c.point, P(2, 0.5f), kTol)); // on B
        CHECK(symmetric(cap, Circle(P(2, 1.5f), 1), N(0, 1), 0.5f));

        const Capsule top(P(-1, 2), P(1, 2), 0.5f);
        const AABB box(P(-2, -2), P(2, 1.8f));
        CHECK(symmetric(top, box, N(0, -1), 0.3f));
        const std::vector<vec2> boxPts = { P(-2, -2), P(2, -2), P(2, 1.8f), P(-2, 1.8f) };
        CHECK(symmetric(top, ConvexPolygon(boxPts), N(0, -1), 0.3f));

        // Crossing cores.
        CHECK(symmetric(Capsule(P(-1, 0), P(1, 0), 0.1f), Capsule(P(0, -1), P(0, 0.5f), 0.1f), N(0, -1), 0.7f));
        // Parallel capsules.
        CHECK(symmetric(cap, Capsule(P(1, 1.5f), P(3, 1.5f), 1), N(0, 1), 0.5f));
        // Capsule against a segment.
        CHECK(symmetric(Capsule(P(2, 0), P(4.2f, 0), 1), Segment(P(5, -1), P(5, 1)), N(1, 0), 0.2f));
        // Circle against a segment (used by casts).
        CHECK(symmetric(Circle(P(0, 0.5f), 1), Segment(P(-2, 0), P(2, 0)), N(0, -1), 0.5f));

        // A zero-length capsule matches the circle.
        const Capsule dot(P(3, 3), P(3, 3), 1);
        const Circle circ(P(3, 3), 1);
        Contact cc, cd;
        const AABB near1(P(3.5f, 0), P(6, 6));      // centre outside the box
        const AABB around(P(2.5f, 0), P(6, 6));     // centre inside, nearest face x = 2.5
        const std::vector<vec2> poly = { P(3.6f, 2), P(6, 2), P(6, 4), P(3.6f, 4) };
        CHECK(collide(circ, near1, cc) && collide(dot, near1, cd) && near(cc.normal, cd.normal, kTol) &&
              near(cc.depth, cd.depth, kTol));
        CHECK(collide(circ, around, cc) && collide(dot, around, cd) && near(cc.normal, cd.normal, kTol) &&
              near(cc.depth, cd.depth, kTol));
        CHECK(collide(circ, ConvexPolygon(poly), cc) && collide(dot, ConvexPolygon(poly), cd) &&
              near(cc.normal, cd.normal, kTol) && near(cc.depth, cd.depth, kTol));
        CHECK(collide(circ, Circle(P(4.5f, 3), 1), cc) && collide(dot, Circle(P(4.5f, 3), 1), cd) &&
              near(cc.normal, cd.normal, kTol) && near(cc.depth, cd.depth, kTol));

        // Apart: no contact.
        CHECK(!collide(cap, Circle(P(2, 2.1f), 1), c));
        CHECK(!collide(cap, Capsule(P(0, 3.1f), P(4, 3.1f), 1), c));
    }
    // Fewer than 3 polygon points: false.
    const vec2 seg[2] = { vec2(0, 0), vec2(1, 0) };
    Contact c;
    CHECK(!collide(Capsule(0, 0, 1, 0, 1), ConvexPolygon(seg), c) && !overlaps(Capsule(0, 0, 1, 0, 1), ConvexPolygon(seg)));
}

static bool hitIs(bool hit, const CastHit& h, float t, const vec2& normal, const vec2& point)
{
    return hit && near(h.t, t, kTol) && near(h.normal, normal, kTol) && near(h.point, point, kTol);
}

static void testCircleCasts()
{
    MIRRORED {
        CastHit h;
        const Circle mover(P(-5, 0), 0.5f);
        CHECK(hitIs(cast(mover, N(10, 0), Circle(P(0, 0), 1), h), h, 0.35f, N(-1, 0), P(-1, 0)));

        const Circle big(P(-5, 1.6f), 1);
        const AABB box(P(-1, -1), P(1, 1));
        CHECK(hitIs(cast(big, N(10, 0), box, h), h, 0.32f, N(-0.8f, 0.6f), P(-1, 1)));
        const std::vector<vec2> boxPts = { P(-1, -1), P(1, -1), P(1, 1), P(-1, 1) };
        CHECK(hitIs(cast(big, N(10, 0), ConvexPolygon(boxPts), h), h, 0.32f, N(-0.8f, 0.6f), P(-1, 1)));

        CHECK(hitIs(cast(mover, N(10, 0), Segment(P(0, -1), P(0, 1)), h), h, 0.45f, N(-1, 0), P(0, 0)));
        CHECK(hitIs(cast(mover, N(10, 0), Capsule(P(0, -1), P(0, 1), 0.5f), h), h, 0.4f, N(-1, 0), P(-0.5f, 0)));

        // Misses: passing beside, and stopping short.
        CHECK(!cast(Circle(P(-5, 3), 0.5f), N(10, 0), Circle(P(0, 0), 1), h));
        CHECK(!cast(mover, N(2, 0), Circle(P(0, 0), 1), h));

        // Starting overlapped: moving in hits at 0, moving away or along does not.
        const Circle inside(P(0.5f, 0), 1);
        CHECK(cast(inside, N(5, 0), Circle(P(2, 0), 1), h) && near(h.t, 0.0f) && near(h.normal, N(-1, 0), kTol));
        CHECK(!cast(inside, N(-5, 0), Circle(P(2, 0), 1), h));
        CHECK(!cast(inside, N(0, 5), Circle(P(2, 0), 1), h));
        // Zero translation: a hit at 0 only when overlapping.
        CHECK(cast(inside, N(0, 0), Circle(P(2, 0), 1), h) && near(h.t, 0.0f));
        CHECK(!cast(mover, N(0, 0), Circle(P(2, 0), 1), h));
    }
    // Far from the origin.
    CastHit h;
    const vec2 far(1e4f, 1e4f);
    CHECK(cast(Circle(far + vec2(-5, 0), 0.5f), vec2(10, 0), Circle(far, 1), h) && near(h.t, 0.35f, 1e-3f));
}

static void testCapsuleCasts()
{
    MIRRORED {
        CastHit h;
        // Side-on into a wall: the contact is the middle of the capsule's side.
        const Capsule upright(P(-5, -1), P(-5, 1), 0.25f);
        CHECK(hitIs(cast(upright, N(10, 0), AABB(P(-1, -3), P(1, 3)), h), h, 0.375f, N(-1, 0), P(-1, 0)));

        // End-on.
        const Capsule arrow(P(-6, 0), P(-4, 0), 0.5f);
        CHECK(hitIs(cast(arrow, N(10, 0), Circle(P(3, 0), 1), h), h, 0.55f, N(-1, 0), P(2, 0)));
        CHECK(hitIs(cast(arrow, N(10, 0), Capsule(P(2, -1), P(2, 1), 0.5f), h), h, 0.5f, N(-1, 0), P(1.5f, 0)));
        CHECK(hitIs(cast(arrow, N(10, 0), Segment(P(2, -1), P(2, 1)), h), h, 0.55f, N(-1, 0), P(2, 0)));
        const std::vector<vec2> tri = { P(3, -2), P(5, 0), P(3, 2) };
        CHECK(hitIs(cast(arrow, N(10, 0), ConvexPolygon(tri), h), h, 0.65f, N(-1, 0), P(3, 0)));

        // A falling capsule lands flat on a box top: the middle of where they touch.
        const Capsule flat(P(-3, 5), P(-1, 5), 0.5f);
        CHECK(hitIs(cast(flat, N(0, -10), AABB(P(-1.5f, -1), P(2, 1)), h), h, 0.35f, N(0, 1), P(-1.25f, 1)));

        // A zero-length capsule casts like a circle.
        CastHit hc;
        const bool a = cast(Circle(P(-5, 1.6f), 1), N(10, 0), AABB(P(-1, -1), P(1, 1)), hc);
        CHECK(a && cast(Capsule(P(-5, 1.6f), P(-5, 1.6f), 1), N(10, 0), AABB(P(-1, -1), P(1, 1)), h) &&
              near(h.t, hc.t, kTol) && near(h.normal, hc.normal, kTol));

        // Misses and starting overlapped.
        CHECK(!cast(arrow, N(10, 0), Circle(P(3, 2), 1), h));
        CHECK(cast(Capsule(P(1, 0), P(3, 0), 0.5f), N(5, 0), Circle(P(4, 0), 1), h) && near(h.t, 0.0f));
        CHECK(!cast(Capsule(P(1, 0), P(3, 0), 0.5f), N(-5, 0), Circle(P(4, 0), 1), h));
        // A polygon with fewer than 3 points is never hit.
        const vec2 seg[2] = { P(0, -1), P(0, 1) };
        CHECK(!cast(arrow, N(10, 0), ConvexPolygon(seg), h));
    }
}

// Review fixes: contact and cast points on the target, in the touching region;
// radius-0 capsules and casts do not tunnel.
static void testReviewFixes()
{
    MIRRORED {
        CastHit h;
        // A capsule landing side-on on small targets: the point is on the target.
        const Capsule plank(P(-5, 0), P(5, 0), 1);
        CHECK(hitIs(cast(plank, N(0, -10), Circle(P(3, -5), 1), h), h, 0.3f, N(0, 1), P(3, -4)));
        const std::vector<vec2> apex = { P(2, -7), P(4, -7), P(3, -5) };
        CHECK(hitIs(cast(plank, N(0, -10), ConvexPolygon(apex), h), h, 0.4f, N(0, 1), P(3, -5)));
        CHECK(hitIs(cast(plank, N(0, -10), AABB(P(3, -8), P(10, -5)), h), h, 0.4f, N(0, 1), P(4, -5)));
        CHECK(hitIs(cast(plank, N(0, -10), Segment(P(4, -5), P(8, -5)), h), h, 0.4f, N(0, 1), P(4.5f, -5)));

        // Radius 0: a capsule is a segment, and nothing passes through.
        RayHit r;
        CHECK(raycast(Ray(P(-1, 0), N(1, 0), 5), Capsule(P(0, -1), P(0, 1), 0), r) && near(r.distance, 1.0f, kTol) &&
              near(r.normal, N(-1, 0), kTol));
        CHECK(cast(Circle(P(-1, 0), 0), N(2, 0), Segment(P(0, -1), P(0, 1)), h) && near(h.t, 0.5f, kTol));
        CHECK(cast(Capsule(P(-1, -1), P(1, -1), 0), N(0, 2), Segment(P(-1, 0), P(1, 0)), h) && near(h.t, 0.5f, kTol));
        CHECK(cast(Circle(P(-1, 0), 0), N(2, 0), Capsule(P(0, -1), P(0, 1), 0), h) && near(h.t, 0.5f, kTol));

        // Crossing cores: the point is inside the overlap, on B.
        Contact c;
        CHECK(collide(Capsule(P(8, -1), P(8, 1), 0.5f), AABB(P(-10, -10), P(10, 10)), c));
        CHECK(near(c.depth, 2.5f, kTol) && near(c.normal, N(-1, 0), kTol) && near(c.point, P(10, 0), kTol));
        CHECK(collide(AABB(P(-1, -1), P(1, 3)), Capsule(P(-20, 0), P(20, 0), 0.5f), c));
        CHECK(near(c.normal, N(0, -1), kTol) && near(c.depth, 1.5f, kTol) && near(c.point, P(0, 0.5f), kTol));
    }
}

} // namespace tests

int main()
{
    using namespace tests;
    testBoxes();
    testCircles();
    testCircleBox();
    testSegments();
    testPolygons();
    testRaycasts();
    testCoords();
    testDegeneratePolygons();
    testCapsuleBasics();
    testConvexHull();
    testOrientedBox();
    testCapsuleOverlaps();
    testCapsuleContacts();
    testCircleCasts();
    testCapsuleCasts();
    testReviewFixes();
    return microtest_summary();
}
