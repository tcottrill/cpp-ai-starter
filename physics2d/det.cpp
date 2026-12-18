// SPDX-License-Identifier: MIT
// det.cpp: see det.h. Only + - * / and comparisons: no C library maths.

#include "det.h"

#include <cstring>
#include <limits>

// No fused multiply-add in this file, whatever the build's default (see fp_strict.h).
#if defined(__clang__)
#pragma STDC FP_CONTRACT OFF
#elif defined(_MSC_VER)
#pragma fp_contract(off)
#endif

namespace aae {
namespace physics {
namespace det {

namespace {

const float kNaN = std::numeric_limits<float>::quiet_NaN();

// 2*pi in three parts (Cody-Waite): k * kTwoPiA is exact for the k this code
// meets, so the reduction loses almost nothing for |x| <= 1e4.
const float kInvTwoPi = 0.159154943091895335769f;
const float kTwoPiA = 6.25f;
const float kTwoPiB = 0.0331853071795864769f;
const float kTwoPiC = static_cast<float>(6.28318530717958647692 - 6.25 - static_cast<double>(0.0331853071795864769f));

// pi and pi/2 in two parts, for folding.
const float kPiA = 3.125f;
const float kPiB = 0.0165926535897932384626f;
const float kPi = 3.14159265358979323846f;
const float kHalfPi = 1.57079632679489661923f;
const float kQuarterPi = 0.785398163397448309616f;
const float kTanEighthPi = 0.414213562373095048802f;

const float kMaxAngle = 1e6f;

float absf(float x) { return x < 0.0f ? -x : x; }

bool signBit(float x)
{
    uint32_t u;
    std::memcpy(&u, &x, sizeof u);
    return (u >> 31) != 0;
}

// x reduced to about [-pi, pi]. False for NaN, infinities and |x| > kMaxAngle.
bool reduce(float x, float& r)
{
    if (!(absf(x) <= kMaxAngle))
        return false;
    const float q = x * kInvTwoPi;
    const int64_t k = static_cast<int64_t>(q + (q >= 0.0f ? 0.5f : -0.5f));
    const float kf = static_cast<float>(k);
    r = ((x - kf * kTwoPiA) - kf * kTwoPiB) - kf * kTwoPiC;
    return true;
}

// Taylor series; on [-pi/2, pi/2] the first omitted term is below 7e-10.
float sinPoly(float x)
{
    const float x2 = x * x;
    return x * (1.0f + x2 * (-1.0f / 6.0f + x2 * (1.0f / 120.0f + x2 * (-1.0f / 5040.0f +
           x2 * (1.0f / 362880.0f + x2 * (-1.0f / 39916800.0f + x2 * (1.0f / 6227020800.0f)))))));
}

float cosPoly(float x)
{
    const float x2 = x * x;
    return 1.0f + x2 * (-0.5f + x2 * (1.0f / 24.0f + x2 * (-1.0f / 720.0f + x2 * (1.0f / 40320.0f +
           x2 * (-1.0f / 3628800.0f + x2 * (1.0f / 479001600.0f + x2 * (-1.0f / 87178291200.0f)))))));
}

// pi - r with pi in two parts; r in [0, pi].
float piMinus(float r) { return (kPiA - r) + kPiB; }

// atan of t for |t| <= tan(pi/8); the first omitted term is below 2e-8.
float atanPoly(float t)
{
    const float t2 = t * t;
    return t * (1.0f + t2 * (-1.0f / 3.0f + t2 * (1.0f / 5.0f + t2 * (-1.0f / 7.0f + t2 * (1.0f / 9.0f +
           t2 * (-1.0f / 11.0f + t2 * (1.0f / 13.0f + t2 * (-1.0f / 15.0f))))))));
}

// atan of a in [0, 1].
float atanUnit(float a)
{
    if (a > kTanEighthPi)
        return kQuarterPi + atanPoly((a - 1.0f) / (a + 1.0f));
    return atanPoly(a);
}

} // namespace

float sin(float x)
{
    float r;
    if (!reduce(x, r))
        return kNaN;
    if (r > kHalfPi)
        r = piMinus(r);           // sin(pi - r) = sin(r)
    else if (r < -kHalfPi)
        r = -piMinus(-r);         // sin(-pi - r) = sin(r)
    return sinPoly(r);
}

float cos(float x)
{
    float r;
    if (!reduce(x, r))
        return kNaN;
    const float a = absf(r);
    if (a > kHalfPi)
        return -cosPoly(piMinus(a)); // cos(r) = -cos(pi - |r|)
    return cosPoly(r);
}

void sincos(float x, float& s, float& c)
{
    s = sin(x);
    c = cos(x);
}

float atan2(float y, float x)
{
    if (y != y || x != x)
        return kNaN;
    const float ax = absf(x);
    const float ay = absf(y);
    float r;
    if (ax == 0.0f && ay == 0.0f)
        r = 0.0f;
    else if (ay > ax)
        r = kHalfPi - atanUnit(ax / ay);
    else
        r = atanUnit(ay / ax);
    if (signBit(x))
        r = kPi - r;
    return signBit(y) ? -r : r;
}

// ----------------------------------------------------------------------------
// Random
// ----------------------------------------------------------------------------

Random::Random(uint64_t seed, uint64_t stream)
{
    state_ = 0;
    inc_ = (stream << 1) | 1u;
    next();
    state_ += seed;
    next();
}

uint32_t Random::next()
{
    const uint64_t old = state_;
    state_ = old * 6364136223846793005ull + inc_;
    const uint32_t xorshifted = static_cast<uint32_t>(((old >> 18) ^ old) >> 27);
    const uint32_t rot = static_cast<uint32_t>(old >> 59);
    return (xorshifted >> rot) | (xorshifted << ((0u - rot) & 31u));
}

uint32_t Random::below(uint32_t n)
{
    if (n == 0)
        return 0;
    const uint32_t threshold = (0u - n) % n;
    for (;;) {
        const uint32_t r = next();
        if (r >= threshold)
            return r % n;
    }
}

float Random::nextFloat()
{
    return static_cast<float>(next() >> 8) * 0x1p-24f;
}

float Random::range(float lo, float hi)
{
    return lo + (hi - lo) * nextFloat();
}

// ----------------------------------------------------------------------------
// Hash
// ----------------------------------------------------------------------------

void Hash::add(uint32_t v)
{
    for (int i = 0; i < 4; ++i) {
        h_ ^= (v >> (8 * i)) & 0xffu;
        h_ *= 1099511628211ull;
    }
}

void Hash::add(uint64_t v)
{
    for (int i = 0; i < 8; ++i) {
        h_ ^= (v >> (8 * i)) & 0xffu;
        h_ *= 1099511628211ull;
    }
}

void Hash::add(float v)
{
    uint32_t u;
    std::memcpy(&u, &v, sizeof u);
    add(u);
}

void Hash::add(const aae::math::vec2& v)
{
    add(v.x);
    add(v.y);
}

float detail::contractionProbe(float a)
{
    return a * a - 1.0f;
}

} // namespace det
} // namespace physics
} // namespace aae
