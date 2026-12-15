// SPDX-License-Identifier: MIT
// MathUtils.h: header-only vector and matrix maths in namespace aae::math.
//
// GLM-style lower-case names: vec2, vec3, vec4 (tvec4<T>), ivec2, ivec3,
// mat2, mat4, dot, length, normalize, cross, ortho, value_ptr, mix, ...
// Matrices are column-major, in the order OpenGL reads them.
// Plain C++17, standard library only.
//
// Including this file undefines the macros min and max (they stay
// undefined). A clamp macro is undefined while the file is read and
// restored at its end.
//
// Short names for a program: using Vec2 = aae::math::vec2;

#ifndef MATHUTILS_H
#define MATHUTILS_H

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif
#ifdef clamp
#pragma push_macro("clamp")
#undef clamp
#define AAE_RESTORE_CLAMP_MACRO 1
#endif

#include <cassert>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <functional>


namespace aae {
namespace math {

// ============================================================================
// Scalars
// ============================================================================

constexpr float pi = 3.14159265358979323846264f;

// Ties and NaN: min and max return the second argument unless the first one
// compares strictly smaller (min) or larger (max).
template<typename T>
inline T min(T a, T b) { return a < b ? a : b; }

template<typename T>
inline T max(T a, T b) { return a > b ? a : b; }

template<typename T>
inline T clamp(T x, T lo, T hi) { return x < lo ? lo : (x > hi ? hi : x); }

inline int sign(int x) { return x > 0 ? 1 : (x < 0 ? -1 : 0); }
inline float sign(float x) { return x > 0.0f ? 1.0f : (x < 0.0f ? -1.0f : 0.0f); }
inline double sign(double x) { return x > 0.0 ? 1.0 : (x < 0.0 ? -1.0 : 0.0); }

inline float radians(float deg) { return deg * (pi / 180.0f); }
inline float degrees(float rad) { return rad * (180.0f / pi); }

// Linear interpolation, a at t = 0 and b at t = 1. Works for any type with
// +, - and * float (the vectors below, float, double; int truncates).
template<typename T>
inline T lerp(const T& a, const T& b, float t) { return static_cast<T>(a + (b - a) * t); }

template<typename T>
inline T mix(const T& a, const T& b, float t) { return lerp(a, b, t); }

template<typename T>
inline void swap(T& a, T& b)
{
    T held = static_cast<T&&>(a);
    a = static_cast<T&&>(b);
    b = static_cast<T&&>(held);
}

// Uniform-ish floats from std::rand (seed with std::srand).
inline float random()
{
    const float u = static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX);
    return 2.0f * u - 1.0f; // [-1, 1]
}

inline float random(float lo, float hi)
{
    const float u = static_cast<float>(std::rand()) / static_cast<float>(RAND_MAX);
    return (hi - lo) * u + lo; // [lo, hi]
}

// ============================================================================
// vec2 / ivec2
// ============================================================================

struct ivec2;

struct vec2 {
    float x = 0.0f;
    float y = 0.0f;

    vec2() = default;
    vec2(float x_, float y_) : x(x_), y(y_) {}
    explicit vec2(float s) : x(s), y(s) {}
    // Integer forms, so that vec2{1, 2} is not a narrowing error.
    vec2(int x_, int y_) : x(static_cast<float>(x_)), y(static_cast<float>(y_)) {}
    explicit vec2(int s) : x(static_cast<float>(s)), y(static_cast<float>(s)) {}
    explicit vec2(const ivec2& v); // below ivec2

    void set(float x_, float y_) { x = x_; y = y_; }

    vec2 operator-() const { return vec2(-x, -y); }

    vec2& operator+=(const vec2& o) { x += o.x; y += o.y; return *this; }
    vec2& operator-=(const vec2& o) { x -= o.x; y -= o.y; return *this; }
    vec2& operator*=(float s) { x *= s; y *= s; return *this; }
    vec2& operator/=(float s) { const float r = 1.0f / s; x *= r; y *= r; return *this; }

    float dot(const vec2& o) const { return x * o.x + y * o.y; }
    vec2 perp() const { return vec2(-y, x); } // rotated 90 degrees counter-clockwise
};

inline vec2 operator+(const vec2& a, const vec2& b) { return vec2(a.x + b.x, a.y + b.y); }
inline vec2 operator-(const vec2& a, const vec2& b) { return vec2(a.x - b.x, a.y - b.y); }
inline vec2 operator*(const vec2& v, float s) { return vec2(v.x * s, v.y * s); }
inline vec2 operator*(float s, const vec2& v) { return v * s; }
inline vec2 operator/(const vec2& v, float s) { const float r = 1.0f / s; return vec2(v.x * r, v.y * r); }

inline float dot(const vec2& a, const vec2& b) { return a.dot(b); }
inline float length2(const vec2& v) { return v.dot(v); }
inline float length(const vec2& v) { return std::sqrt(length2(v)); }
inline float distance(const vec2& a, const vec2& b) { return length(a - b); }

// Unit vector, or (0, 0) when v is too short to have a direction.
inline vec2 normalize(const vec2& v)
{
    const float len2 = length2(v);
    if (!(len2 > FLT_EPSILON * FLT_EPSILON))
        return vec2(0.0f, 0.0f);
    return v * (1.0f / std::sqrt(len2));
}

inline vec2 min(const vec2& a, const vec2& b) { return vec2(min(a.x, b.x), min(a.y, b.y)); }
inline vec2 max(const vec2& a, const vec2& b) { return vec2(max(a.x, b.x), max(a.y, b.y)); }
inline vec2 clamp(const vec2& v, const vec2& lo, const vec2& hi)
{
    return vec2(clamp(v.x, lo.x, hi.x), clamp(v.y, lo.y, hi.y));
}

inline vec2 perp(const vec2& v) { return v.perp(); }
inline vec2 perp_cw(const vec2& v) { return vec2(v.y, -v.x); } // 90 degrees clockwise

struct ivec2 {
    int x = 0;
    int y = 0;

    ivec2() = default;
    ivec2(int x_, int y_) : x(x_), y(y_) {}
    explicit ivec2(int s) : x(s), y(s) {}
    // Truncates toward zero. Explicit, as in GLM.
    explicit ivec2(const vec2& v) : x(static_cast<int>(v.x)), y(static_cast<int>(v.y)) {}

    ivec2 operator-() const { return ivec2(-x, -y); }

    ivec2& operator+=(const ivec2& o) { x += o.x; y += o.y; return *this; }
    ivec2& operator-=(const ivec2& o) { x -= o.x; y -= o.y; return *this; }
    ivec2& operator*=(int s) { x *= s; y *= s; return *this; }
    ivec2& operator/=(int s) { x /= s; y /= s; return *this; }
};

inline vec2::vec2(const ivec2& v) : x(static_cast<float>(v.x)), y(static_cast<float>(v.y)) {}

inline ivec2 operator+(const ivec2& a, const ivec2& b) { return ivec2(a.x + b.x, a.y + b.y); }
inline ivec2 operator-(const ivec2& a, const ivec2& b) { return ivec2(a.x - b.x, a.y - b.y); }
inline ivec2 operator*(const ivec2& v, int s) { return ivec2(v.x * s, v.y * s); }
inline ivec2 operator*(int s, const ivec2& v) { return v * s; }
inline ivec2 operator/(const ivec2& v, int s) { return ivec2(v.x / s, v.y / s); }

inline bool operator==(const ivec2& a, const ivec2& b) { return a.x == b.x && a.y == b.y; }
inline bool operator!=(const ivec2& a, const ivec2& b) { return !(a == b); }

inline int dot(const ivec2& a, const ivec2& b) { return a.x * b.x + a.y * b.y; }

inline ivec2 min(const ivec2& a, const ivec2& b) { return ivec2(min<int>(a.x, b.x), min<int>(a.y, b.y)); }
inline ivec2 max(const ivec2& a, const ivec2& b) { return ivec2(max<int>(a.x, b.x), max<int>(a.y, b.y)); }
inline ivec2 clamp(const ivec2& v, const ivec2& lo, const ivec2& hi)
{
    return ivec2(clamp<int>(v.x, lo.x, hi.x), clamp<int>(v.y, lo.y, hi.y));
}

inline vec2 to_vec2(const ivec2& v) { return vec2(v); }
inline ivec2 to_ivec2(const vec2& v) { return ivec2(v); }

// ============================================================================
// vec3 / ivec3
// ============================================================================

struct vec3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;

    vec3() = default;
    vec3(float x_, float y_, float z_) : x(x_), y(y_), z(z_) {}
    explicit vec3(float s) : x(s), y(s), z(s) {}
    vec3(int x_, int y_, int z_)
        : x(static_cast<float>(x_)), y(static_cast<float>(y_)), z(static_cast<float>(z_)) {}
    explicit vec3(int s) : vec3(static_cast<float>(s)) {}

    vec3 operator-() const { return vec3(-x, -y, -z); }

    vec3& operator+=(const vec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    vec3& operator-=(const vec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    vec3& operator*=(float s) { x *= s; y *= s; z *= s; return *this; }
    vec3& operator/=(float s) { const float r = 1.0f / s; return *this *= r; }

    float dot(const vec3& o) const { return x * o.x + y * o.y + z * o.z; }
};

inline vec3 operator+(const vec3& a, const vec3& b) { return vec3(a.x + b.x, a.y + b.y, a.z + b.z); }
inline vec3 operator-(const vec3& a, const vec3& b) { return vec3(a.x - b.x, a.y - b.y, a.z - b.z); }
inline vec3 operator*(const vec3& v, float s) { return vec3(v.x * s, v.y * s, v.z * s); }
inline vec3 operator*(float s, const vec3& v) { return v * s; }
inline vec3 operator/(const vec3& v, float s) { return v * (1.0f / s); }

inline float length2(const vec3& v) { return v.dot(v); }
inline float length(const vec3& v) { return std::sqrt(length2(v)); }
inline float distance(const vec3& a, const vec3& b) { return length(a - b); }

inline vec3 normalize(const vec3& v)
{
    const float len2 = length2(v);
    if (!(len2 > FLT_EPSILON * FLT_EPSILON))
        return vec3(0.0f, 0.0f, 0.0f);
    return v * (1.0f / std::sqrt(len2));
}

// Right-handed: cross(x axis, y axis) is the z axis.
inline vec3 cross(const vec3& a, const vec3& b)
{
    return vec3(a.y * b.z - a.z * b.y,
                a.z * b.x - a.x * b.z,
                a.x * b.y - a.y * b.x);
}

inline vec3 min(const vec3& a, const vec3& b) { return vec3(min(a.x, b.x), min(a.y, b.y), min(a.z, b.z)); }
inline vec3 max(const vec3& a, const vec3& b) { return vec3(max(a.x, b.x), max(a.y, b.y), max(a.z, b.z)); }
inline vec3 clamp(const vec3& v, const vec3& lo, const vec3& hi)
{
    return vec3(clamp(v.x, lo.x, hi.x), clamp(v.y, lo.y, hi.y), clamp(v.z, lo.z, hi.z));
}

struct ivec3 {
    int x = 0;
    int y = 0;
    int z = 0;

    ivec3() = default;
    ivec3(int x_, int y_, int z_) : x(x_), y(y_), z(z_) {}
    explicit ivec3(int s) : x(s), y(s), z(s) {}
    explicit ivec3(const vec3& v)
        : x(static_cast<int>(v.x)), y(static_cast<int>(v.y)), z(static_cast<int>(v.z)) {}

    ivec3 operator-() const { return ivec3(-x, -y, -z); }

    ivec3& operator+=(const ivec3& o) { x += o.x; y += o.y; z += o.z; return *this; }
    ivec3& operator-=(const ivec3& o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    ivec3& operator*=(int s) { x *= s; y *= s; z *= s; return *this; }
    ivec3& operator/=(int s) { x /= s; y /= s; z /= s; return *this; }
};

inline ivec3 operator+(const ivec3& a, const ivec3& b) { return ivec3(a.x + b.x, a.y + b.y, a.z + b.z); }
inline ivec3 operator-(const ivec3& a, const ivec3& b) { return ivec3(a.x - b.x, a.y - b.y, a.z - b.z); }
inline ivec3 operator*(const ivec3& v, int s) { return ivec3(v.x * s, v.y * s, v.z * s); }
inline ivec3 operator*(int s, const ivec3& v) { return v * s; }
inline ivec3 operator/(const ivec3& v, int s) { return ivec3(v.x / s, v.y / s, v.z / s); }

inline bool operator==(const ivec3& a, const ivec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
inline bool operator!=(const ivec3& a, const ivec3& b) { return !(a == b); }

inline int dot(const ivec3& a, const ivec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

inline ivec3 min(const ivec3& a, const ivec3& b)
{
    return ivec3(min<int>(a.x, b.x), min<int>(a.y, b.y), min<int>(a.z, b.z));
}
inline ivec3 max(const ivec3& a, const ivec3& b)
{
    return ivec3(max<int>(a.x, b.x), max<int>(a.y, b.y), max<int>(a.z, b.z));
}
inline ivec3 clamp(const ivec3& v, const ivec3& lo, const ivec3& hi)
{
    return ivec3(clamp<int>(v.x, lo.x, hi.x), clamp<int>(v.y, lo.y, hi.y), clamp<int>(v.z, lo.z, hi.z));
}

// ============================================================================
// tvec4<T>: vec4 (float), vec4f, vec4d, vec4i. Components also read as
// r, g, b, a (the same storage as x, y, z, w).
//
// The nameless structs inside the union are a compiler extension that MSVC,
// GCC and Clang all support. The pragmas around the struct switch off the
// warning about it for this declaration only, so a file that includes this
// header sees no warning, at any warning level.
// ============================================================================

#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-anonymous-struct"
#pragma clang diagnostic ignored "-Wnested-anon-types"
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#elif defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4201) // nameless struct/union
#endif

template<typename T>
struct tvec4 {
    union {
        struct { T x, y, z, w; };
        struct { T r, g, b, a; };
    };

    tvec4() : x(T(0)), y(T(0)), z(T(0)), w(T(0)) {}
    tvec4(T x_, T y_, T z_, T w_) : x(x_), y(y_), z(z_), w(w_) {}
    explicit tvec4(T s) : x(s), y(s), z(s), w(s) {}

    template<typename U>
    explicit tvec4(const tvec4<U>& o)
        : x(static_cast<T>(o.x)), y(static_cast<T>(o.y)), z(static_cast<T>(o.z)), w(static_cast<T>(o.w)) {}

    tvec4 operator-() const { return tvec4(-x, -y, -z, -w); }

    tvec4& operator+=(const tvec4& o) { x += o.x; y += o.y; z += o.z; w += o.w; return *this; }
    tvec4& operator-=(const tvec4& o) { x -= o.x; y -= o.y; z -= o.z; w -= o.w; return *this; }
    tvec4& operator*=(T s) { x *= s; y *= s; z *= s; w *= s; return *this; }
    tvec4& operator/=(T s) { x /= s; y /= s; z /= s; w /= s; return *this; }

    T dot(const tvec4& o) const { return x * o.x + y * o.y + z * o.z + w * o.w; }
};

#if defined(__clang__)
#pragma clang diagnostic pop
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#elif defined(_MSC_VER)
#pragma warning(pop)
#endif

using vec4f = tvec4<float>;
using vec4d = tvec4<double>;
using vec4i = tvec4<int>;
using vec4 = vec4f;

template<typename T>
inline tvec4<T> operator+(const tvec4<T>& a, const tvec4<T>& b) { tvec4<T> r = a; r += b; return r; }
template<typename T>
inline tvec4<T> operator-(const tvec4<T>& a, const tvec4<T>& b) { tvec4<T> r = a; r -= b; return r; }
template<typename T>
inline tvec4<T> operator*(const tvec4<T>& v, T s) { tvec4<T> r = v; r *= s; return r; }
template<typename T>
inline tvec4<T> operator*(T s, const tvec4<T>& v) { return tvec4<T>(s * v.x, s * v.y, s * v.z, s * v.w); }
template<typename T>
inline tvec4<T> operator/(const tvec4<T>& v, T s) { tvec4<T> r = v; r /= s; return r; }

template<typename T>
inline bool operator==(const tvec4<T>& a, const tvec4<T>& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}
template<typename T>
inline bool operator!=(const tvec4<T>& a, const tvec4<T>& b) { return !(a == b); }

template<typename T>
inline T dot(const tvec4<T>& a, const tvec4<T>& b) { return a.dot(b); }
template<typename T>
inline T length2(const tvec4<T>& v) { return dot(v, v); }

inline float length(const vec4f& v) { return std::sqrt(length2(v)); }
inline double length(const vec4d& v) { return std::sqrt(length2(v)); }
inline float distance(const vec4f& a, const vec4f& b) { return length(a - b); }
inline double distance(const vec4d& a, const vec4d& b) { return length(a - b); }

inline vec4f normalize(const vec4f& v)
{
    const float len2 = length2(v);
    if (!(len2 > FLT_EPSILON * FLT_EPSILON))
        return vec4f(0.0f);
    return v * (1.0f / std::sqrt(len2));
}

inline vec4d normalize(const vec4d& v)
{
    const double len2 = length2(v);
    if (!(len2 > DBL_EPSILON * DBL_EPSILON))
        return vec4d(0.0);
    return v * (1.0 / std::sqrt(len2));
}

template<typename T>
inline tvec4<T> min(const tvec4<T>& a, const tvec4<T>& b)
{
    return tvec4<T>(min<T>(a.x, b.x), min<T>(a.y, b.y), min<T>(a.z, b.z), min<T>(a.w, b.w));
}
template<typename T>
inline tvec4<T> max(const tvec4<T>& a, const tvec4<T>& b)
{
    return tvec4<T>(max<T>(a.x, b.x), max<T>(a.y, b.y), max<T>(a.z, b.z), max<T>(a.w, b.w));
}
template<typename T>
inline tvec4<T> clamp(const tvec4<T>& v, const tvec4<T>& lo, const tvec4<T>& hi)
{
    return tvec4<T>(clamp<T>(v.x, lo.x, hi.x), clamp<T>(v.y, lo.y, hi.y),
                    clamp<T>(v.z, lo.z, hi.z), clamp<T>(v.w, lo.w, hi.w));
}

// ============================================================================
// mat2, mat4 (column-major: m[0..1] is the first column of mat2,
// m[0..3] the first column of mat4, m[12..14] the mat4 translation)
// ============================================================================

struct mat2 {
    float m[4];

    mat2() : m{ 1.0f, 0.0f, 0.0f, 1.0f } {}
    // Column by column: (c0x, c0y) then (c1x, c1y).
    mat2(float c0x, float c0y, float c1x, float c1y) : m{ c0x, c0y, c1x, c1y } {}

    // Counter-clockwise rotation by the given angle in radians.
    static mat2 rotation(float radians)
    {
        const float c = std::cos(radians);
        const float s = std::sin(radians);
        return mat2(c, s, -s, c);
    }
};

inline vec2 operator*(const mat2& A, const vec2& v)
{
    return vec2(A.m[0] * v.x + A.m[2] * v.y,
                A.m[1] * v.x + A.m[3] * v.y);
}

inline mat2 operator*(const mat2& A, const mat2& B)
{
    const vec2 c0 = A * vec2(B.m[0], B.m[1]);
    const vec2 c1 = A * vec2(B.m[2], B.m[3]);
    return mat2(c0.x, c0.y, c1.x, c1.y);
}

struct mat4 {
    float m[16];

    mat4() : m{ 1.0f, 0.0f, 0.0f, 0.0f,
                0.0f, 1.0f, 0.0f, 0.0f,
                0.0f, 0.0f, 1.0f, 0.0f,
                0.0f, 0.0f, 0.0f, 1.0f } {}

    operator const float*() const { return m; }
};

// Orthographic projection to OpenGL clip space (z from -1 to 1), like glOrtho.
inline mat4 make_ortho(float left, float right, float bottom, float top, float near_val, float far_val)
{
    const float w = right - left;
    const float h = top - bottom;
    const float d = far_val - near_val;
    assert(w != 0.0f && h != 0.0f && d != 0.0f);

    mat4 P; // identity; only the scale diagonal and the translation column change
    P.m[0] = 2.0f / w;
    P.m[5] = 2.0f / h;
    P.m[10] = -2.0f / d;
    P.m[12] = -(right + left) / w;
    P.m[13] = -(top + bottom) / h;
    P.m[14] = -(far_val + near_val) / d;
    return P;
}

inline mat4 ortho(float left, float right, float bottom, float top, float near_val, float far_val)
{
    return make_ortho(left, right, bottom, top, near_val, far_val);
}

inline mat4 ortho(float left, float right, float bottom, float top)
{
    return make_ortho(left, right, bottom, top, -1.0f, 1.0f);
}

// ============================================================================
// value_ptr: pointer to the first scalar, for glUniform* and friends.
// ============================================================================

inline const float* value_ptr(const vec2& v) { return &v.x; }
inline float* value_ptr(vec2& v) { return &v.x; }
inline const int* value_ptr(const ivec2& v) { return &v.x; }
inline int* value_ptr(ivec2& v) { return &v.x; }
inline const float* value_ptr(const vec3& v) { return &v.x; }
inline float* value_ptr(vec3& v) { return &v.x; }
inline const int* value_ptr(const ivec3& v) { return &v.x; }
inline int* value_ptr(ivec3& v) { return &v.x; }
inline const float* value_ptr(const vec4f& v) { return &v.x; }
inline float* value_ptr(vec4f& v) { return &v.x; }
inline const double* value_ptr(const vec4d& v) { return &v.x; }
inline double* value_ptr(vec4d& v) { return &v.x; }
inline const int* value_ptr(const vec4i& v) { return &v.x; }
inline int* value_ptr(vec4i& v) { return &v.x; }
inline const float* value_ptr(const mat2& M) { return M.m; }
inline float* value_ptr(mat2& M) { return M.m; }
inline const float* value_ptr(const mat4& M) { return M.m; }
inline float* value_ptr(mat4& M) { return M.m; }

} // namespace math
} // namespace aae

// std::hash for ivec2, so it can key an unordered_map or unordered_set.
namespace std {
template<>
struct hash<aae::math::ivec2> {
    size_t operator()(const aae::math::ivec2& v) const noexcept
    {
        const uint64_t hi = static_cast<uint32_t>(v.x);
        const uint64_t lo = static_cast<uint32_t>(v.y);
        return static_cast<size_t>((hi << 32) ^ lo);
    }
};
} // namespace std

#ifdef AAE_RESTORE_CLAMP_MACRO
#pragma pop_macro("clamp")
#undef AAE_RESTORE_CLAMP_MACRO
#endif

#endif // MATHUTILS_H
