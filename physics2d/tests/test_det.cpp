// SPDX-License-Identifier: MIT
// Tests for det.h: deterministic trig, PCG32 random, FNV-1a state hash, and the
// strict floating-point build settings they depend on.

#include "../det.h"
#include "microtest.h"

#include <cinttypes>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace det = aae::physics::det;

namespace {

const float kPi = 3.14159265358979323846f;

uint32_t bits(float f)
{
    uint32_t u;
    std::memcpy(&u, &f, sizeof u);
    return u;
}

float angleDiff(float a, float b)
{
    float d = a - b;
    if (d > kPi) d -= 2.0f * kPi;
    if (d < -kPi) d += 2.0f * kPi;
    return std::fabs(d);
}

void testSinCos()
{
    float worstSin = 0.0f, worstCos = 0.0f;
    for (int i = 0; i <= 10000; ++i) {
        const float x = -2.0f * kPi + (4.0f * kPi) * (static_cast<float>(i) / 10000.0f);
        worstSin = std::fmax(worstSin, static_cast<float>(std::fabs(det::sin(x) - std::sin(static_cast<double>(x)))));
        worstCos = std::fmax(worstCos, static_cast<float>(std::fabs(det::cos(x) - std::cos(static_cast<double>(x)))));
    }
    CHECK(worstSin <= 2e-6f);
    CHECK(worstCos <= 2e-6f);

    const float large[] = { 100.0f, 1000.0f, 9999.5f, -5000.25f };
    for (float x : large) {
        CHECK(std::fabs(det::sin(x) - std::sin(static_cast<double>(x))) <= 1e-4);
        CHECK(std::fabs(det::cos(x) - std::cos(static_cast<double>(x))) <= 1e-4);
    }

    for (int i = 0; i < 100; ++i) {
        const float x = -50.0f + static_cast<float>(i) * 1.01f;
        float s, c;
        det::sincos(x, s, c);
        CHECK(bits(s) == bits(det::sin(x)) && bits(c) == bits(det::cos(x)));
    }
    CHECK(det::sin(0.0f) == 0.0f);
    CHECK(det::cos(0.0f) == 1.0f);
}

void testAtan2()
{
    float worst = 0.0f;
    for (int i = 1; i <= 1000; ++i) {
        const float a = -kPi + (2.0f * kPi) * (static_cast<float>(i) / 1000.0f);
        worst = std::fmax(worst, angleDiff(det::atan2(det::sin(a), det::cos(a)), a));
    }
    CHECK(worst <= 2e-6f);

    CHECK(det::atan2(0.0f, 0.0f) == 0.0f);
    CHECK(det::atan2(+0.0f, -1.0f) == kPi);
    CHECK(det::atan2(-0.0f, -1.0f) == -kPi);
    CHECK(det::atan2(1.0f, 0.0f) == kPi / 2.0f);
    CHECK(det::atan2(-1.0f, 0.0f) == -kPi / 2.0f);
    CHECK(near(det::atan2(1.0f, 1.0f), kPi / 4.0f, 1e-6f));
    CHECK(near(det::atan2(-3.0f, -3.0f), -3.0f * kPi / 4.0f, 1e-6f));
}

void testNonFinite()
{
    CHECK(std::isnan(det::sin(NAN)));
    CHECK(std::isnan(det::sin(INFINITY)));
    CHECK(std::isnan(det::cos(-INFINITY)));
    CHECK(std::isnan(det::atan2(NAN, 1.0f)));
    CHECK(std::isnan(det::atan2(1.0f, NAN)));
    // Outside +-1e6 radians the result is defined as NaN (no float has a useful
    // angle there: the spacing between floats is already 0.0625).
    CHECK(std::isnan(det::sin(1e30f)));
    CHECK(std::isnan(det::cos(-2e6f)));
    CHECK(!std::isnan(det::sin(1e6f)));
}

// Exact results, recorded from the first MSVC build. Every build must reproduce
// them bit for bit: this is the cross-compiler determinism check for det.
void testReferenceValues()
{
    const float in[16] = { 0.0f, 0.5f, 1.0f, -1.0f, 2.5f, 3.14159f, -3.0f, 10.0f,
                           100.0f, 1000.0f, 0.001f, -0.75f, 6.0f, 1e-7f, 42.42f, -123.456f };
    static const uint32_t expectSin[16] = { 0x00000000u, 0x3ef57744u, 0x3f576aa4u, 0xbf576aa4u, 0x3f193579u, 0x362a2000u, 0xbe1081c4u, 0xbf0b44f6u, 0xbf01a12eu, 0x3f53ae5fu, 0x3a83126du, 0xbf2e7fe1u, 0xbe8f0f8cu, 0x33d6bf95u, 0xbf7ffda2u, 0x3f4dcee4u };
    static const uint32_t expectCos[16] = { 0x3f800000u, 0x3f60a940u, 0x3f0a5140u, 0x3f0a5140u, 0xbf4d17bfu, 0xbf800000u, 0xbf7d7026u, 0xbf56cd65u, 0x3f5cc0eeu, 0x3f0ff816u, 0x3f7ffff8u, 0x3f3b4ff6u, 0x3f75cdb8u, 0x3f800000u, 0x3c0b37c0u, 0xbf183f1au };
    static const uint32_t expectAtan2[16] = { 0x00000000u, 0x3f0f005eu, 0x3fa3c167u, 0xbed1fc37u, 0x40012c18u, 0x400676dcu, 0xbf1bf223u, 0x40125abau, 0x401660b3u, 0x4016c13cu, 0x3a49cdf1u, 0xbeb3929du, 0x400f0f05u, 0x33a530eau, 0x4015ccf4u, 0xbf47b89du };

    bool ok = true;
    for (int i = 0; i < 16; ++i) {
        ok &= bits(det::sin(in[i])) == expectSin[i];
        ok &= bits(det::cos(in[i])) == expectCos[i];
        ok &= bits(det::atan2(in[i], 1.3f - in[i])) == expectAtan2[i];
    }
    CHECK(ok);
    if (!ok) {
        const char* names[3] = { "expectSin", "expectCos", "expectAtan2" };
        for (int t = 0; t < 3; ++t) {
            std::printf("    static const uint32_t %s[16] = {", names[t]);
            for (int i = 0; i < 16; ++i) {
                const float v = t == 0 ? det::sin(in[i]) : t == 1 ? det::cos(in[i])
                                                                  : det::atan2(in[i], 1.3f - in[i]);
                std::printf("%s0x%08" PRIx32 "u", i ? ", " : " ", bits(v));
            }
            std::printf(" };\n");
        }
    }
}

void testRandom()
{
    det::Random r(42, 54);
    const uint32_t expect[6] = { 0xa15c02b7u, 0x7b47f409u, 0xba1d3330u, 0x83d2f293u, 0xbfa4784bu, 0xcbed606eu };
    for (uint32_t e : expect)
        CHECK(r.next() == e);

    CHECK(r.below(0) == 0u);
    CHECK(r.below(1) == 0u);
    bool inRange = true;
    for (int i = 0; i < 10000; ++i)
        inRange &= r.below(6) < 6u;
    CHECK(inRange);

    bool unit = true;
    for (int i = 0; i < 10000; ++i) {
        const float f = r.nextFloat();
        unit &= f >= 0.0f && f < 1.0f;
    }
    CHECK(unit);
    CHECK(r.range(2.0f, 2.0f) == 2.0f);

    const uint64_t state = r.state(), inc = r.increment();
    uint32_t first[8];
    for (uint32_t& v : first)
        v = r.next();
    r.setState(state, inc);
    bool same = true;
    for (uint32_t v : first)
        same &= r.next() == v;
    CHECK(same);
}

uint64_t fnvReference(const unsigned char* bytes, std::size_t n)
{
    uint64_t h = 14695981039346656037ull;
    for (std::size_t i = 0; i < n; ++i) {
        h ^= bytes[i];
        h *= 1099511628211ull;
    }
    return h;
}

void testHash()
{
    CHECK(det::Hash().value() == 14695981039346656037ull);
    CHECK(fnvReference(nullptr, 0) == 0xcbf29ce484222325ull);
    const unsigned char a[1] = { 'a' };
    CHECK(fnvReference(a, 1) == 0xaf63dc4c8601ec8cull); // published FNV-1a 64 vector

    const unsigned char abcd[4] = { 'a', 'b', 'c', 'd' };
    det::Hash h;
    h.add(uint32_t(0x64636261u)); // little-endian bytes "abcd"
    CHECK(h.value() == fnvReference(abcd, 4));

    det::Hash h64;
    h64.add(uint64_t(0x0807060504030201ull));
    const unsigned char eight[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    CHECK(h64.value() == fnvReference(eight, 8));

    det::Hash pz, nz;
    pz.add(0.0f);
    nz.add(-0.0f);
    CHECK(pz.value() != nz.value()); // bit patterns, by design

    det::Hash ab, ab2, ba;
    ab.add(aae::math::vec2(1.0f, 2.0f));
    ab2.add(1.0f); ab2.add(2.0f);
    ba.add(aae::math::vec2(2.0f, 1.0f));
    CHECK(ab.value() == ab2.value());
    CHECK(ab.value() != ba.value());
}

void testContraction()
{
    // Fused multiply-add would keep the 2^-24 term that the separate multiply
    // rounds away. Checked twice: in this file, and inside the library (det.cpp),
    // which is what game builds actually run.
    volatile float a = 1.0f + 0x1p-12f;
    const float p = a * a - 1.0f;
    CHECK(p == 0x1p-11f);
    CHECK(det::detail::contractionProbe(a) == 0x1p-11f);
}

} // namespace

int main()
{
    testSinCos();
    testAtan2();
    testNonFinite();
    testReferenceValues();
    testRandom();
    testHash();
    testContraction();
    return microtest_summary();
}
