// SPDX-License-Identifier: MIT
// det.h: deterministic maths for physics2d and for game code that affects play.
//
// The same inputs give bit-identical results on every supported build (MSVC,
// GCC, Clang; x64 and ARM64), so replays recorded on one machine play back on
// another. That holds only with strict floating point: no fast maths and no
// fused multiply-add (MSVC /fp:precise, GCC / Clang -ffp-contract=off). This
// header refuses to compile under fast maths.
//
// What is here:
//   sin, cos, sincos, atan2  built from + - * / only (the C library's versions
//                            differ between compilers and runtimes)
//   Random                   PCG32 random numbers; seed it and save the seed
//                            (or state()) in the replay. Never use std::rand
//                            for anything that affects play.
//   Hash                     FNV-1a 64 over the bit patterns of values, for
//                            checking two runs reached the same state
//
// Plain C++17, standard library only.

#pragma once

#include "fp_strict.h"

#include <cstdint>

#include "MathUtils.h"

namespace aae {
namespace physics {
namespace det {

// Angles in radians. Accurate to about 2e-6 for |x| <= 2*pi and 1e-4 for
// |x| <= 1e4. Inputs beyond +-1e6, infinities and NaN return NaN.
float sin(float x);
float cos(float x);
void sincos(float x, float& s, float& c); // same bits as sin(x) and cos(x)

// Angle of (x, y) in [-pi, pi], accurate to about 2e-6. Signed zeros follow
// the C library: atan2(+0, -1) = pi, atan2(-0, -1) = -pi, atan2(0, 0) = 0.
// NaN in either argument returns NaN.
float atan2(float y, float x);

// PCG32 (XSH RR, 64-bit state), the reference algorithm from pcg-random.org.
class Random {
public:
    explicit Random(uint64_t seed, uint64_t stream = 54);

    uint32_t next();                    // uniform 32 bits
    uint32_t below(uint32_t n);         // uniform in [0, n), unbiased; 0 when n is 0
    float nextFloat();                  // uniform in [0, 1), 24 bits
    float range(float lo, float hi);    // lo + (hi - lo) * nextFloat()

    // Save and restore the whole generator (for replays and rewinds).
    uint64_t state() const { return state_; }
    uint64_t increment() const { return inc_; }
    void setState(uint64_t state, uint64_t increment) { state_ = state; inc_ = increment; }

private:
    uint64_t state_ = 0;
    uint64_t inc_ = 1;
};

// FNV-1a 64. Values are hashed by their bytes, least significant first, so
// +0.0 and -0.0 hash differently, as do different NaN payloads.
class Hash {
public:
    void add(uint32_t v);
    void add(uint64_t v);
    void add(float v);
    void add(const aae::math::vec2& v);
    uint64_t value() const { return h_; }

private:
    uint64_t h_ = 14695981039346656037ull;
};

namespace detail {
// a * a - 1, computed inside the library with the library's own build settings.
// The tests call it to prove that build does not fuse multiply-add.
float contractionProbe(float a);
} // namespace detail

} // namespace det
} // namespace physics
} // namespace aae
