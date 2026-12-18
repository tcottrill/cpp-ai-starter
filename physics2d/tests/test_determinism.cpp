// SPDX-License-Identifier: MIT
// Cross-platform determinism scene: 1,000 circles bouncing in a box for 600
// steps, with contacts from collision2d, raycasts, det:: trig and det::Random.
// Every step's state goes into one hash; the final hash is stored below and
// must be the same on every supported build (MSVC, g++, clang).
// Build with -DDET_TRACE to print the hash after every step, to find the first
// step where two builds part ways.

#include "../collision2d.h"
#include "../det.h"
#include "microtest.h"

#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace col = aae::collision;
namespace det = aae::physics::det;
using aae::math::vec2;

namespace {

const float kPi = 3.14159265358979323846f;
const float kBox = 100.0f;
const int kCount = 1000;
const int kSteps = 600;
const float kH = 1.0f / 60.0f;

// The hash every build must reach. Set from the first MSVC run (it printed the value).
constexpr uint64_t kExpectedHash = 0x3af3054746f12335ull;

struct Ball {
    vec2 p;
    vec2 v;
    float r;
};

void walls(Ball& b)
{
    if (b.p.x - b.r < 0.0f) { b.p.x = b.r; b.v.x = b.v.x < 0.0f ? -b.v.x : b.v.x; }
    if (b.p.x + b.r > kBox) { b.p.x = kBox - b.r; b.v.x = b.v.x > 0.0f ? -b.v.x : b.v.x; }
    if (b.p.y - b.r < 0.0f) { b.p.y = b.r; b.v.y = b.v.y < 0.0f ? -b.v.y : b.v.y; }
    if (b.p.y + b.r > kBox) { b.p.y = kBox - b.r; b.v.y = b.v.y > 0.0f ? -b.v.y : b.v.y; }
}

uint64_t runScene()
{
    det::Random rng(2026, 1215);
    std::vector<Ball> balls(kCount);
    for (Ball& b : balls) {
        b.r = rng.range(0.1f, 0.5f);
        b.p = vec2(rng.range(0.0f, kBox), rng.range(0.0f, kBox));
        float s, c;
        det::sincos(rng.range(-kPi, kPi), s, c);
        const float speed = rng.range(1.0f, 10.0f);
        b.v = vec2(c * speed, s * speed);
    }

    det::Hash hash;
    for (int step = 0; step < kSteps; ++step) {
        for (Ball& b : balls) {
            b.p += b.v * kH;
            walls(b);
        }

        for (int i = 0; i < kCount; ++i) {
            for (int j = i + 1; j < kCount; ++j) {
                Ball& a = balls[i];
                Ball& b = balls[j];
                col::Contact c;
                if (!col::collide(col::Circle(a.p, a.r), col::Circle(b.p, b.r), c))
                    continue;
                a.p -= c.normal * (c.depth * 0.5f);
                b.p += c.normal * (c.depth * 0.5f);
                const float an = aae::math::dot(a.v, c.normal);
                const float bn = aae::math::dot(b.v, c.normal);
                if (an > bn) { // approaching: equal masses swap their normal speeds
                    a.v += c.normal * (bn - an);
                    b.v += c.normal * (an - bn);
                }
            }
        }

        if (step % 60 == 59) {
            for (int k = 0; k < 32; ++k) {
                float s, c;
                det::sincos(static_cast<float>(k) * (2.0f * kPi / 32.0f), s, c);
                const col::Ray ray(vec2(kBox * 0.5f, kBox * 0.5f), vec2(c, s), 200.0f);
                float nearest = -1.0f;
                for (const Ball& b : balls) {
                    col::RayHit hit;
                    if (col::raycast(ray, col::Circle(b.p, b.r), hit) && (nearest < 0.0f || hit.distance < nearest))
                        nearest = hit.distance;
                }
                hash.add(nearest);
            }
        }

        for (const Ball& b : balls) {
            hash.add(b.p);
            hash.add(b.v);
        }
#ifdef DET_TRACE
        std::printf("step %d %016" PRIx64 "\n", step, hash.value());
#endif
    }
    return hash.value();
}

} // namespace

int main()
{
    const uint64_t first = runScene();
    const uint64_t second = runScene();
    CHECK(first == second); // the same build gives the same result every run
    CHECK(first == kExpectedHash);
    std::printf("determinism hash: 0x%016" PRIx64 "\n", first);
    return microtest_summary();
}
