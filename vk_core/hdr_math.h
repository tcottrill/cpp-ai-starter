// SPDX-License-Identifier: MIT
// -----------------------------------------------------------------------------
// hdr_math.h - HDR10 output maths and setting helpers, in plain C++.
//
// An HDR encode shader is the code that runs on the GPU; this header is its
// CPU mirror plus the small rules around it (setting parsing, level clamping,
// half-float readback for screenshots). It exists so those rules can be unit
// tested without a GPU or an HDR display (tests/cpu_tests.cpp). Keep a shader
// and this header in step.
//
// Scene values are LINEAR light, BT.709 primaries, 1.0 = paper white (SDR
// white). No dependency beyond the C++ standard library. ASCII-only comments.
// -----------------------------------------------------------------------------
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

namespace hdr {

// HDR request, as a program setting (config key "hdr").
//   kModeTest runs the whole HDR frame path (float scene image, encode pass,
//   float screenshots) but presents on the ordinary SDR swapchain, with the
//   encode pass copying values through instead of PQ-encoding them. The
//   picture is the SDR picture. It needs no HDR display, so automated runs
//   and machines with HDR switched off can exercise the path.
enum Mode { kModeOff = 0, kModeAuto = 1, kModeOn = 2, kModeTest = 3 };

// How SDR-range values are mapped before scaling to nits.
//   kToneSrgb    exact: linear in, linear out (what Windows does to an SDR
//                window on an HDR desktop; shadows look slightly lifted).
//   kToneGamma22 the look of an SDR monitor: the sRGB-encoded value is decoded
//                with a 2.2 power curve, as such a monitor does.
enum Tone { kToneSrgb = 0, kToneGamma22 = 1 };

// Setting limits and defaults, in one place for the config reader, the
// settings screen and the tests.
constexpr float kPaperWhiteMin = 80.0f;
constexpr float kPaperWhiteMax = 500.0f;
constexpr float kPaperWhiteDefault = 200.0f;
constexpr float kPeakMin = 80.0f;
constexpr float kPeakMax = 10000.0f;
constexpr float kPeakDefault = 1000.0f;
constexpr float kHeadroomNitsMax = 10000.0f;

inline bool EqualsNoCase(const char* a, const char* b)
{
    if (!a || !b) return false;
    for (; *a && *b; ++a, ++b)
    {
        char ca = *a, cb = *b;
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return *a == 0 && *b == 0;
}

// "off" / "auto" / "on" / "test" (any case; also 0/1/2, false/true). Anything
// else returns fallback.
inline int ParseMode(const char* text, int fallback)
{
    if (EqualsNoCase(text, "off") || EqualsNoCase(text, "0") || EqualsNoCase(text, "false")) return kModeOff;
    if (EqualsNoCase(text, "auto") || EqualsNoCase(text, "1")) return kModeAuto;
    if (EqualsNoCase(text, "on") || EqualsNoCase(text, "2") || EqualsNoCase(text, "true")) return kModeOn;
    if (EqualsNoCase(text, "test")) return kModeTest;
    return fallback;
}

inline const char* ModeName(int mode)
{
    return mode == kModeTest ? "test" : (mode == kModeOn ? "on" : (mode == kModeAuto ? "auto" : "off"));
}

// "gamma22" (also "2.2") / "srgb". Anything else returns fallback.
inline int ParseTone(const char* text, int fallback)
{
    if (EqualsNoCase(text, "gamma22") || EqualsNoCase(text, "2.2") || EqualsNoCase(text, "gamma2.2")) return kToneGamma22;
    if (EqualsNoCase(text, "srgb")) return kToneSrgb;
    return fallback;
}

inline const char* ToneName(int tone)
{
    return tone == kToneGamma22 ? "gamma22" : "srgb";
}

// Clamp that also turns NaN into lo.
inline float ClampOr(float v, float lo, float hi)
{
    if (!(v >= lo)) return lo;
    return v > hi ? hi : v;
}

inline float ClampPaperWhite(float nits) { return ClampOr(nits, kPaperWhiteMin, kPaperWhiteMax); }
inline float ClampPeak(float nits) { return ClampOr(nits, kPeakMin, kPeakMax); }
inline float ClampHeadroomNits(float nits) { return ClampOr(nits, 0.0f, kHeadroomNitsMax); }

// The settings give headroom as nits above the peak; the encode pass takes it as a
// multiplier of the peak (ceiling = peak * multiplier). Never below 1.
inline float HeadroomMultiplier(float peakNits, float headroomNits)
{
    if (!(peakNits > 0.0f) || !(headroomNits > 0.0f)) return 1.0f;
    return (peakNits + headroomNits) / peakNits;
}

// Output levels in nits from the settings: the peak in use (the setting
// capped at the display maximum when known, never below paper white) and the
// absolute ceiling (peak * headroom, same display cap, never below the peak).
// Values up to the peak pass unchanged; above it they roll off toward the
// ceiling. displayMaxNits <= 0 means unknown.
inline void OutputLevels(float paperWhite, float peakSetting, float headroomMul,
                         float displayMaxNits, float& peak, float& ceiling)
{
    peak = peakSetting;
    if (displayMaxNits > 0.0f && peak > displayMaxNits) peak = displayMaxNits;
    if (peak < paperWhite) peak = paperWhite;

    ceiling = peak * ((headroomMul > 1.0f) ? headroomMul : 1.0f);
    if (displayMaxNits > 0.0f && ceiling > displayMaxNits) ceiling = displayMaxNits;
    if (ceiling < peak) ceiling = peak;
}

// sRGB encode (linear -> display-referred), the exact piecewise curve.
inline float SrgbEncode(float lin)
{
    if (!(lin > 0.0f)) return 0.0f;
    if (lin >= 1.0f) return 1.0f;
    return (lin <= 0.0031308f) ? lin * 12.92f : 1.055f * std::pow(lin, 1.0f / 2.4f) - 0.055f;
}

// One channel through the SDR tone choice. Values above 1.0 (brighter than
// paper white) are left alone in both modes: the curve only reshapes the SDR
// range, and it is continuous at 1.0 (both curves map 1 to 1).
inline float SdrTone(float lin, int tone)
{
    if (!(lin > 0.0f)) return 0.0f;
    if (tone != kToneGamma22 || lin >= 1.0f) return lin;
    return std::pow(SrgbEncode(lin), 2.2f);
}

// The value the brightest channel is limited to. Unchanged up to peak, then an
// exponential shoulder that approaches ceiling. All three channels are scaled
// by (result / m), which keeps the hue.
inline float SoftLimitNits(float m, float peak, float ceiling)
{
    if (!(m > peak)) return m;
    const float room = ceiling - peak;
    return (room > 0.0f) ? peak + room * (1.0f - std::exp(-(m - peak) / room)) : peak;
}

// BT.709 primaries -> BT.2020 primaries (linear light). Rows sum to 1, so
// white stays white.
inline void Bt709ToBt2020(const float in[3], float out[3])
{
    const float r = in[0], g = in[1], b = in[2];
    out[0] = 0.6274f * r + 0.3293f * g + 0.0433f * b;
    out[1] = 0.0691f * r + 0.9195f * g + 0.0114f * b;
    out[2] = 0.0164f * r + 0.0880f * g + 0.8956f * b;
}

// SMPTE ST.2084 (PQ) inverse EOTF: nits (0..10000) -> signal (0..1).
inline float PqEncode(float nits)
{
    const float m1 = 0.1593017578125f;
    const float m2 = 78.84375f;
    const float c1 = 0.8359375f;
    const float c2 = 18.8515625f;
    const float c3 = 18.6875f;
    const float y = ClampOr(nits, 0.0f, 10000.0f) / 10000.0f;
    const float ym = std::pow(y, m1);
    return std::pow((c1 + c2 * ym) / (1.0f + c3 * ym), m2);
}

// The whole encode for one pixel, as the fragment shader does it.
inline void EncodePixel(const float linear709[3], float paperWhite, float peak,
                        float ceiling, int tone, float outPq2020[3])
{
    float nits[3];
    for (int i = 0; i < 3; ++i)
        nits[i] = SdrTone(linear709[i], tone) * paperWhite;

    const float m = (nits[0] > nits[1]) ? ((nits[0] > nits[2]) ? nits[0] : nits[2])
                                        : ((nits[1] > nits[2]) ? nits[1] : nits[2]);
    if (m > peak)
    {
        const float k = SoftLimitNits(m, peak, ceiling) / m;
        for (int i = 0; i < 3; ++i) nits[i] *= k;
    }

    float rec2020[3];
    Bt709ToBt2020(nits, rec2020);
    for (int i = 0; i < 3; ++i) outPq2020[i] = PqEncode(rec2020[i]);
}

// IEEE 754 binary16 -> float. Used to read the RGBA16F scene image back for
// screenshots.
inline float HalfToFloat(uint16_t h)
{
    const uint32_t sign = (uint32_t)(h & 0x8000u) << 16;
    uint32_t exp = (h >> 10) & 0x1Fu;
    uint32_t mant = h & 0x3FFu;
    uint32_t bits;
    if (exp == 0)
    {
        if (mant == 0)
        {
            bits = sign;
        }
        else
        {
            // Subnormal: renormalize.
            int e = -1;
            do { ++e; mant <<= 1; } while ((mant & 0x400u) == 0);
            mant &= 0x3FFu;
            bits = sign | ((uint32_t)(127 - 15 - e) << 23) | (mant << 13);
        }
    }
    else if (exp == 31)
    {
        bits = sign | 0x7F800000u | (mant << 13);
    }
    else
    {
        bits = sign | ((exp - 15 + 127) << 23) | (mant << 13);
    }
    float f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
}

// Linear scene value -> 8-bit sRGB, clamped to the SDR range. This is what an
// *_SRGB swapchain stores for the same value, so an HDR-mode screenshot
// matches an SDR-mode one. NaN becomes 0.
inline uint8_t LinearToSrgb8(float lin)
{
    const float e = SrgbEncode(lin);
    return (uint8_t)(e * 255.0f + 0.5f);
}

} // namespace hdr
