// SPDX-License-Identifier: MIT
// CPU-only tests for vk_core: present-mode policy, the format pipeline table,
// the HDR maths and the barrier masks. No GPU, no window, no Vulkan runtime:
// the barrier test records into a capture function, never a device.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>

#include "microtest.h"
#include "vk_core.h"
#include "hdr_math.h"
#include "vk_hdr.h"        // module-private: the values the frame code hands the encode pass
#include "vk_internal.h"   // module-private: the core's swapchain acquire barrier

#define CHECK_NEAR(a, b, eps) CHECK(std::fabs((a) - (b)) <= (eps))
static bool Near(float a, float b, float tol) { return std::fabs(a - b) <= tol; }

// ---------------------------------------------------------------- present mode

static const VkPresentModeKHR FIFO = VK_PRESENT_MODE_FIFO_KHR;
static const VkPresentModeKHR IMM  = VK_PRESENT_MODE_IMMEDIATE_KHR;
static const VkPresentModeKHR MBX  = VK_PRESENT_MODE_MAILBOX_KHR;

template <size_t N>
static VkPresentModeKHR Choose(bool vsync, VkPresentPref pref, const VkPresentModeKHR (&m)[N])
{
    return VK_ChoosePresentMode(vsync, pref, m, (uint32_t)N);
}

static void present_strict()
{
    const VkPresentModeKHR all[] = { FIFO, IMM, MBX };
    const VkPresentModeKHR noImm[] = { FIFO, MBX };
    const VkPresentModeKHR onlyImm[] = { IMM };
    // vsync: FIFO whatever is offered (even when FIFO is not listed).
    CHECK_EQ(Choose(true, VkPresentPref::Strict, all), FIFO);
    CHECK_EQ(Choose(true, VkPresentPref::Strict, noImm), FIFO);
    CHECK_EQ(Choose(true, VkPresentPref::Strict, onlyImm), FIFO);
    // no vsync: IMMEDIATE, else MAILBOX, else FIFO.
    CHECK_EQ(Choose(false, VkPresentPref::Strict, all), IMM);
    CHECK_EQ(Choose(false, VkPresentPref::Strict, noImm), MBX);
    const VkPresentModeKHR fifoOnly[] = { FIFO };
    CHECK_EQ(Choose(false, VkPresentPref::Strict, fifoOnly), FIFO);
}

static void present_low_latency()
{
    const VkPresentModeKHR all[] = { FIFO, IMM, MBX };
    const VkPresentModeKHR noMbx[] = { FIFO, IMM };
    const VkPresentModeKHR fifoOnly[] = { FIFO };
    // MAILBOX when offered, either vsync setting.
    CHECK_EQ(Choose(true, VkPresentPref::LowLatency, all), MBX);
    CHECK_EQ(Choose(false, VkPresentPref::LowLatency, all), MBX);
    // Else FIFO with vsync, IMMEDIATE without (FIFO if IMMEDIATE is absent).
    CHECK_EQ(Choose(true, VkPresentPref::LowLatency, noMbx), FIFO);
    CHECK_EQ(Choose(false, VkPresentPref::LowLatency, noMbx), IMM);
    CHECK_EQ(Choose(false, VkPresentPref::LowLatency, fifoOnly), FIFO);
    CHECK_EQ(Choose(true, VkPresentPref::LowLatency, fifoOnly), FIFO);
}

static void present_empty()
{
    CHECK_EQ(VK_ChoosePresentMode(true,  VkPresentPref::Strict,     nullptr, 0), FIFO);
    CHECK_EQ(VK_ChoosePresentMode(false, VkPresentPref::Strict,     nullptr, 0), FIFO);
    CHECK_EQ(VK_ChoosePresentMode(true,  VkPresentPref::LowLatency, nullptr, 0), FIFO);
    CHECK_EQ(VK_ChoosePresentMode(false, VkPresentPref::LowLatency, nullptr, 0), FIFO);
}

// Whether the mode the policy chose needs the program's own frame limiter.
template <size_t N>
static bool Limit(bool vsync, VkPresentPref pref, const VkPresentModeKHR (&m)[N])
{
    return VK_PresentModeNeedsLimiter(Choose(vsync, pref, m));
}

static void present_needs_limiter()
{
    // FIFO and FIFO_RELAXED pace the loop; everything else never blocks.
    CHECK(!VK_PresentModeNeedsLimiter(FIFO));
    CHECK(!VK_PresentModeNeedsLimiter(VK_PRESENT_MODE_FIFO_RELAXED_KHR));
    CHECK(VK_PresentModeNeedsLimiter(MBX));
    CHECK(VK_PresentModeNeedsLimiter(IMM));
    CHECK(VK_PresentModeNeedsLimiter(VK_PRESENT_MODE_SHARED_DEMAND_REFRESH_KHR));

    // Every combination the policy tests above cover.
    const VkPresentModeKHR all[] = { FIFO, IMM, MBX };
    const VkPresentModeKHR noImm[] = { FIFO, MBX };
    const VkPresentModeKHR onlyImm[] = { IMM };
    const VkPresentModeKHR noMbx[] = { FIFO, IMM };
    const VkPresentModeKHR fifoOnly[] = { FIFO };
    // Strict + vsync: FIFO, no limiter.
    CHECK(!Limit(true, VkPresentPref::Strict, all));
    CHECK(!Limit(true, VkPresentPref::Strict, noImm));
    CHECK(!Limit(true, VkPresentPref::Strict, onlyImm));
    // Strict without vsync: IMMEDIATE or MAILBOX need one; FIFO does not.
    CHECK(Limit(false, VkPresentPref::Strict, all));
    CHECK(Limit(false, VkPresentPref::Strict, noImm));
    CHECK(!Limit(false, VkPresentPref::Strict, fifoOnly));
    // LowLatency: MAILBOX when offered, either vsync setting.
    CHECK(Limit(true, VkPresentPref::LowLatency, all));
    CHECK(Limit(false, VkPresentPref::LowLatency, all));
    // LowLatency without MAILBOX: FIFO with vsync, IMMEDIATE without.
    CHECK(!Limit(true, VkPresentPref::LowLatency, noMbx));
    CHECK(Limit(false, VkPresentPref::LowLatency, noMbx));
    CHECK(!Limit(false, VkPresentPref::LowLatency, fifoOnly));
    CHECK(!Limit(true, VkPresentPref::LowLatency, fifoOnly));
    // Nothing offered: FIFO, no limiter.
    CHECK(!VK_PresentModeNeedsLimiter(VK_ChoosePresentMode(true,  VkPresentPref::Strict,     nullptr, 0)));
    CHECK(!VK_PresentModeNeedsLimiter(VK_ChoosePresentMode(false, VkPresentPref::Strict,     nullptr, 0)));
    CHECK(!VK_PresentModeNeedsLimiter(VK_ChoosePresentMode(true,  VkPresentPref::LowLatency, nullptr, 0)));
    CHECK(!VK_PresentModeNeedsLimiter(VK_ChoosePresentMode(false, VkPresentPref::LowLatency, nullptr, 0)));
}

// ------------------------------------------------------------ format pipelines

static VkPipeline Fake(uintptr_t n) { return (VkPipeline)n; }

static VkPipelineKey Key(VkFormat c, VkFormat d, uint32_t s)
{
    VkPipelineKey k{};
    k.color = c; k.depth = d; k.samples = s;
    return k;
}

static void pipelines_add_find()
{
    VkFormatPipelines t;
    const VkPipelineKey a = Key(VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_UNDEFINED, 1);
    CHECK(t.Find(a) == VK_NULL_HANDLE);
    CHECK(t.Add(a, Fake(1)));
    CHECK(t.Find(a) == Fake(1));

    // Same colour, different depth or samples: distinct entries.
    const VkPipelineKey b = Key(VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_D32_SFLOAT, 1);
    const VkPipelineKey c = Key(VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_UNDEFINED, 4);
    CHECK(!(a == b));
    CHECK(!(a == c));
    CHECK(a == Key(VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_UNDEFINED, 1));
    CHECK(t.Add(b, Fake(2)));
    CHECK(t.Add(c, Fake(3)));
    CHECK(t.Find(a) == Fake(1));
    CHECK(t.Find(b) == Fake(2));
    CHECK(t.Find(c) == Fake(3));
    CHECK(t.Find(Key(VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_UNDEFINED, 1)) == VK_NULL_HANDLE);
}

static void pipelines_duplicate_and_full()
{
    VkFormatPipelines t;
    CHECK(t.Add(Key(VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_UNDEFINED, 1), Fake(1)));
    CHECK(!t.Add(Key(VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_UNDEFINED, 1), Fake(99)));  // duplicate
    CHECK(t.Find(Key(VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_UNDEFINED, 1)) == Fake(1));

    for (uint32_t s = 2; s <= 8; ++s)   // fills slots 2..8
        CHECK(t.Add(Key(VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_UNDEFINED, s), Fake(s)));
    CHECK(!t.Add(Key(VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_UNDEFINED, 1), Fake(50)));  // ninth
    CHECK(t.Find(Key(VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_UNDEFINED, 1)) == VK_NULL_HANDLE);
}

static void pipelines_foreach_clear()
{
    VkFormatPipelines t;
    t.Add(Key(VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_UNDEFINED, 1), Fake(1));
    t.Add(Key(VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_UNDEFINED, 2), Fake(2));
    uintptr_t sum = 0; int n = 0;
    t.ForEach([&](VkPipeline p) { sum += (uintptr_t)p; ++n; });
    CHECK_EQ(n, 2);
    CHECK_EQ((long long)sum, 3LL);
    t.Clear();
    n = 0;
    t.ForEach([&](VkPipeline) { ++n; });
    CHECK_EQ(n, 0);
    CHECK(t.Find(Key(VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_UNDEFINED, 1)) == VK_NULL_HANDLE);
    CHECK(t.Add(Key(VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_UNDEFINED, 1), Fake(7)));  // reusable
}

// ------------------------------------------------------------------- hdr_math
// The checks of the two programs this module was extracted from, every one
// kept where it exercises a function this header has (PQ points, soft
// limit). Checks of one program's CRT beam helpers are not carried over:
// those helpers are not part of this header.

static void hdr_pq()
{
    using namespace hdr;
    CHECK_NEAR(PqEncode(100.0f), 0.5081f, 0.0005f);
    CHECK_NEAR(PqEncode(203.0f), 0.5807f, 0.0005f);
    CHECK_NEAR(PqEncode(1000.0f), 0.7518f, 0.0005f);
    CHECK_NEAR(PqEncode(10000.0f), 1.0f, 0.0001f);
    CHECK(PqEncode(0.0f) < 0.0001f);
    CHECK_NEAR(PqEncode(20000.0f), 1.0f, 0.0001f);
    CHECK(PqEncode(-5.0f) < 0.0001f);
    CHECK(PqEncode(std::numeric_limits<float>::quiet_NaN()) < 0.0001f);
    bool rising = true;
    float prev = -1.0f;
    for (float n = 0.0f; n <= 10000.0f; n += 50.0f)
    {
        const float v = PqEncode(n);
        if (v < prev) rising = false;
        prev = v;
    }
    CHECK(rising);
    // AAE known points (looser tolerance).
    CHECK_NEAR(PqEncode(100.0f), 0.508f, 0.002f);
    CHECK_NEAR(PqEncode(1000.0f), 0.752f, 0.002f);
    CHECK_NEAR(PqEncode(10000.0f), 1.0f, 0.0005f);
    CHECK_NEAR(PqEncode(0.0f), 0.0f, 0.0005f);
    CHECK_NEAR(PqEncode(-5.0f), 0.0f, 0.0005f);
}

static void hdr_primaries()
{
    using namespace hdr;
    const float white[3] = { 1.0f, 1.0f, 1.0f };
    float out[3];
    Bt709ToBt2020(white, out);
    CHECK(Near(out[0], 1.0f, 0.0002f) && Near(out[1], 1.0f, 0.0002f) && Near(out[2], 1.0f, 0.0002f));
    const float red[3] = { 1.0f, 0.0f, 0.0f };
    Bt709ToBt2020(red, out);
    CHECK(Near(out[0], 0.6274f, 0.0001f) && Near(out[1], 0.0691f, 0.0001f) && Near(out[2], 0.0164f, 0.0001f));
}

static void hdr_soft_limit()
{
    using namespace hdr;
    CHECK(SoftLimitNits(500.0f, 1000.0f, 1500.0f) == 500.0f);
    CHECK(SoftLimitNits(1000.0f, 1000.0f, 1500.0f) == 1000.0f);
    const float v = SoftLimitNits(1200.0f, 1000.0f, 1500.0f);
    CHECK(v > 1000.0f && v < 1200.0f);
    CHECK(SoftLimitNits(100000.0f, 1000.0f, 1500.0f) <= 1500.0f);
    CHECK(Near(SoftLimitNits(100000.0f, 1000.0f, 1500.0f), 1500.0f, 0.5f));
    CHECK(SoftLimitNits(5000.0f, 1000.0f, 1000.0f) == 1000.0f);

    // AAE checks.
    CHECK_EQ(SoftLimitNits(150.0f, 1000.0f, 2000.0f), 150.0f);
    CHECK_EQ(SoftLimitNits(1000.0f, 1000.0f, 2000.0f), 1000.0f);
    CHECK_NEAR(SoftLimitNits(1001.0f, 1000.0f, 2000.0f), 1001.0f, 0.01f);
    float prev = 1000.0f;
    for (float n = 1100.0f; n <= 20000.0f; n += 100.0f)
    {
        const float r = SoftLimitNits(n, 1000.0f, 2000.0f);
        CHECK(r > prev || r >= 1999.99f);
        CHECK(r <= 2000.0f);
        CHECK(r <= n);
        prev = r;
    }
    CHECK(SoftLimitNits(4595.0f, 1000.0f, 2000.0f) > 1900.0f);
    CHECK_EQ(SoftLimitNits(4595.0f, 1000.0f, 1000.0f), 1000.0f);
}

static void hdr_levels()
{
    using namespace hdr;
    float peak = 0.0f, ceiling = 0.0f;
    OutputLevels(200.0f, 1000.0f, 1.0f, 0.0f, peak, ceiling);
    CHECK(peak == 1000.0f && ceiling == 1000.0f);
    OutputLevels(200.0f, 1000.0f, 1.0f, 600.0f, peak, ceiling);
    CHECK(peak == 600.0f && ceiling == 600.0f);
    OutputLevels(300.0f, 100.0f, 1.0f, 0.0f, peak, ceiling);
    CHECK(peak == 300.0f && ceiling == 300.0f);
    OutputLevels(200.0f, 1000.0f, 1.5f, 0.0f, peak, ceiling);
    CHECK(peak == 1000.0f && Near(ceiling, 1500.0f, 0.01f));
    OutputLevels(200.0f, 1000.0f, 1.5f, 1200.0f, peak, ceiling);
    CHECK(peak == 1000.0f && ceiling == 1200.0f);
    OutputLevels(200.0f, 1000.0f, 0.25f, 0.0f, peak, ceiling);
    CHECK(ceiling == 1000.0f);
    CHECK(Near(HeadroomMultiplier(1000.0f, 500.0f), 1.5f, 0.0001f));
    CHECK(HeadroomMultiplier(1000.0f, 0.0f) == 1.0f);
    CHECK(HeadroomMultiplier(0.0f, 500.0f) == 1.0f);
    CHECK(ClampPaperWhite(10.0f) == kPaperWhiteMin && ClampPaperWhite(9999.0f) == kPaperWhiteMax &&
          ClampPaperWhite(200.0f) == 200.0f);
    CHECK(ClampPaperWhite(std::numeric_limits<float>::quiet_NaN()) == kPaperWhiteMin);
}

static void hdr_tone()
{
    using namespace hdr;
    CHECK(SdrTone(0.25f, kToneSrgb) == 0.25f);
    CHECK(Near(SdrTone(1.0f, kToneGamma22), 1.0f, 0.0001f));
    CHECK(SdrTone(0.0f, kToneGamma22) == 0.0f);
    CHECK(SdrTone(0.01f, kToneGamma22) < 0.01f);
    CHECK(Near(SdrTone(0.01f, kToneGamma22), 0.00628f, 0.0003f));
    CHECK(SdrTone(2.5f, kToneGamma22) == 2.5f);
    CHECK(SdrTone(-1.0f, kToneSrgb) == 0.0f && SdrTone(-1.0f, kToneGamma22) == 0.0f);
}

static void hdr_pixel()
{
    using namespace hdr;
    const float white[3] = { 1.0f, 1.0f, 1.0f };
    float pq[3];
    EncodePixel(white, 200.0f, 1000.0f, 1000.0f, kToneGamma22, pq);
    const float expect = PqEncode(200.0f);
    CHECK(Near(pq[0], expect, 0.0005f) && Near(pq[1], expect, 0.0005f) && Near(pq[2], expect, 0.0005f));
    EncodePixel(white, 100.0f, 1000.0f, 1000.0f, kToneSrgb, pq);
    CHECK(Near(pq[0], 0.5081f, 0.0005f));

    const float black[3] = { 0.0f, 0.0f, 0.0f };
    EncodePixel(black, 200.0f, 1000.0f, 1000.0f, kToneGamma22, pq);
    CHECK(pq[0] < 0.0001f && pq[1] < 0.0001f && pq[2] < 0.0001f);

    const float bright[3] = { 10.0f, 10.0f, 10.0f };
    EncodePixel(bright, 200.0f, 1000.0f, 1000.0f, kToneGamma22, pq);
    CHECK(Near(pq[0], PqEncode(1000.0f), 0.0005f));

    const float hot[3] = { 20.0f, 10.0f, 0.0f };
    const float nitsOut[3] = { 20.0f * 200.0f, 10.0f * 200.0f, 0.0f };
    const float k = SoftLimitNits(nitsOut[0], 1000.0f, 1000.0f) / nitsOut[0];
    float rec[3];
    const float limited[3] = { nitsOut[0] * k, nitsOut[1] * k, nitsOut[2] * k };
    Bt709ToBt2020(limited, rec);
    EncodePixel(hot, 200.0f, 1000.0f, 1000.0f, kToneSrgb, pq);
    CHECK(Near(pq[0], PqEncode(rec[0]), 0.0005f) && Near(pq[1], PqEncode(rec[1]), 0.0005f));
}

static void hdr_parsing()
{
    using namespace hdr;
    CHECK(ParseMode("off", kModeAuto) == kModeOff && ParseMode("AUTO", kModeOff) == kModeAuto &&
          ParseMode("On", kModeOff) == kModeOn);
    CHECK(ParseMode("0", kModeAuto) == kModeOff && ParseMode("2", kModeOff) == kModeOn);
    CHECK(ParseMode("test", kModeOff) == kModeTest && std::strcmp(ModeName(kModeTest), "test") == 0);
    CHECK(ParseMode("banana", kModeAuto) == kModeAuto && ParseMode("", kModeOff) == kModeOff &&
          ParseMode(nullptr, kModeAuto) == kModeAuto);
    CHECK(ParseTone("gamma22", kToneSrgb) == kToneGamma22 && ParseTone("SRGB", kToneGamma22) == kToneSrgb &&
          ParseTone("2.2", kToneSrgb) == kToneGamma22 && ParseTone("x", kToneGamma22) == kToneGamma22);
    CHECK(std::strcmp(ModeName(kModeAuto), "auto") == 0 && std::strcmp(ToneName(kToneGamma22), "gamma22") == 0);
}

static void hdr_readback()
{
    using namespace hdr;
    CHECK(HalfToFloat(0x3C00) == 1.0f);
    CHECK(HalfToFloat(0x3800) == 0.5f);
    CHECK(HalfToFloat(0x0000) == 0.0f);
    CHECK(HalfToFloat(0xBC00) == -1.0f);
    CHECK(HalfToFloat(0x4000) == 2.0f);
    CHECK(std::isinf(HalfToFloat(0x7C00)));
    CHECK(std::isnan(HalfToFloat(0x7E00)));
    CHECK(Near(HalfToFloat(0x0001), 5.9604645e-8f, 1e-12f));
    CHECK(Near(HalfToFloat(0x03FF), 6.0975552e-5f, 1e-9f));
    CHECK(LinearToSrgb8(0.0f) == 0 && LinearToSrgb8(1.0f) == 255);
    CHECK(LinearToSrgb8(0.18f) == 118);
    CHECK(LinearToSrgb8(0.5f) == 188);
    CHECK(LinearToSrgb8(7.0f) == 255 && LinearToSrgb8(-3.0f) == 0);
    CHECK(LinearToSrgb8(std::numeric_limits<float>::quiet_NaN()) == 0);
    CHECK(LinearToSrgb8(std::numeric_limits<float>::infinity()) == 255);
}

// The encode ceiling and effective peak the frame code pushes to the encode
// shader (and the HDR10 metadata it sends) must be hdr_math's results, not a
// second copy of the level maths.
static void hdr_encode_values()
{
    const float displays[3] = { 0.0f, 600.0f, 1500.0f };
    const float wantPeak[3] = { 1000.0f, 600.0f, 1000.0f };
    const float wantCeil[3] = { 1000.0f, 600.0f, 1000.0f };
    for (int i = 0; i < 3; ++i) {
        float refPeak = 0.0f, refCeil = 0.0f;
        hdr::OutputLevels(200.0f, 1000.0f, 1.0f, displays[i], refPeak, refCeil);
        CHECK(refPeak == wantPeak[i] && refCeil == wantCeil[i]);   // the reference itself

        VkContext ctx;
        ctx.hdrPaperWhite = 200.0f;
        ctx.hdrPeak = 1000.0f;
        ctx.hdrHeadroom = 1.0f;
        ctx.hdrSdrTone = hdr::kToneGamma22;
        ctx.displayMaxNits = displays[i];
        ctx.hdrSdrSwapchain = false;
        const VkHdrEncodePush p = VkHdrEncodeValues(ctx);
        CHECK(p.peakNits == refPeak);
        CHECK(p.ceilNits == refCeil);
        CHECK(p.paperWhite == 200.0f);
        CHECK(p.sdrTone == 1.0f && p.passThrough == 0.0f);

        const VkHdrMetadataLevels m = VkHdrMetadataValues(ctx);
        CHECK(m.maxLuminance == refCeil);
        CHECK(m.maxContentLightLevel == refCeil);
        CHECK(m.maxFrameAverageLightLevel == (200.0f < refCeil ? 200.0f : refCeil));

        ctx.hdrSdrSwapchain = true;    // test mode: values copied through
        ctx.hdrSdrTone = hdr::kToneSrgb;
        const VkHdrEncodePush t = VkHdrEncodeValues(ctx);
        CHECK(t.passThrough == 1.0f && t.sdrTone == 0.0f);
        CHECK(t.peakNits == refPeak && t.ceilNits == refCeil);
    }

    // The setters' clamping (VK_SetHdrLevels) is the pure function below.
    float pw = 0.0f, pk = 0.0f, hr = 0.0f;
    VkHdrClampLevels(10.0f, 99999.0f, std::numeric_limits<float>::quiet_NaN(), pw, pk, hr);
    CHECK(pw == hdr::kPaperWhiteMin && pk == hdr::kPeakMax && hr == 1.0f);
    VkHdrClampLevels(200.0f, 1000.0f, 1.5f, pw, pk, hr);
    CHECK(pw == 200.0f && pk == 1000.0f && hr == 1.5f);
    VkHdrClampLevels(200.0f, 1000.0f, 0.5f, pw, pk, hr);
    CHECK(hr == 1.0f);
}

// ---------------------------------------------------------------- barrier masks
// VK_CmdImageBarrier and the core's swapchain acquire barrier, recorded into
// a capture instead of a command buffer. Every row is a layout pair the module
// itself records (plus the public pairs it documents); the masks are the ones
// the frame code has always used, bit for bit. Only the public UNDEFINED ->
// COLOR_ATTACHMENT row changed on purpose: it now waits for earlier colour
// writes, and equals what the screen pass recorded by hand for its MSAA image.

static VkImageMemoryBarrier2 g_barrier{};
static VkDependencyInfo g_dep{};
static int g_barrierCalls = 0;

static VKAPI_ATTR void VKAPI_CALL CaptureBarrier(VkCommandBuffer, const VkDependencyInfo* dep)
{
    ++g_barrierCalls;
    g_dep = *dep;
    if (dep->imageMemoryBarrierCount == 1 && dep->pImageMemoryBarriers)
        g_barrier = dep->pImageMemoryBarriers[0];
}

struct MaskRow {
    const char* what;
    VkImageLayout from, to;
    VkPipelineStageFlags2 srcStage;
    VkAccessFlags2 srcAccess;
    VkPipelineStageFlags2 dstStage;
    VkAccessFlags2 dstAccess;
};

static bool BarrierIs(const MaskRow& r, VkImage image, VkImageAspectFlags aspect, uint32_t base, uint32_t count)
{
    const VkImageMemoryBarrier2& b = g_barrier;
    const bool ok = g_barrierCalls == 1 && g_dep.imageMemoryBarrierCount == 1 && g_dep.memoryBarrierCount == 0 &&
                    g_dep.bufferMemoryBarrierCount == 0 && g_dep.dependencyFlags == 0 &&
                    b.sType == VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2 && b.pNext == nullptr &&
                    b.oldLayout == r.from && b.newLayout == r.to && b.image == image &&
                    b.srcQueueFamilyIndex == VK_QUEUE_FAMILY_IGNORED && b.dstQueueFamilyIndex == VK_QUEUE_FAMILY_IGNORED &&
                    b.subresourceRange.aspectMask == aspect && b.subresourceRange.baseMipLevel == base &&
                    b.subresourceRange.levelCount == count && b.subresourceRange.baseArrayLayer == 0 &&
                    b.subresourceRange.layerCount == 1 &&
                    b.srcStageMask == r.srcStage && b.srcAccessMask == r.srcAccess &&
                    b.dstStageMask == r.dstStage && b.dstAccessMask == r.dstAccess;
    if (!ok)
        std::printf("  barrier %s: calls %d, src 0x%llx/0x%llx dst 0x%llx/0x%llx\n", r.what, g_barrierCalls,
                    (unsigned long long)b.srcStageMask, (unsigned long long)b.srcAccessMask,
                    (unsigned long long)b.dstStageMask, (unsigned long long)b.dstAccessMask);
    return ok;
}

static void barrier_masks()
{
    const VkPipelineStageFlags2 CAO = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    const VkPipelineStageFlags2 XFER = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT;
    const VkPipelineStageFlags2 SHADERS = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
    const VkPipelineStageFlags2 TESTS = VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                                        VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT;
    const VkAccessFlags2 CW = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT;
    const VkAccessFlags2 CRW = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | CW;
    const VkAccessFlags2 DW = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    const VkAccessFlags2 DRW = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | DW;
    const VkAccessFlags2 TW = VK_ACCESS_2_TRANSFER_WRITE_BIT, TR = VK_ACCESS_2_TRANSFER_READ_BIT;
    const VkAccessFlags2 SR = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
    const VkImageLayout UNDEF = VK_IMAGE_LAYOUT_UNDEFINED, COLOR = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        PRESENT = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, DS = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                        TSRC = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, TDST = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                        READ = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const MaskRow rows[] = {
        // The swapchain release (VK_EndFrame) and the PRESENT_SRC acquire.
        { "COLOR->PRESENT (release)", COLOR, PRESENT, CAO, CW, VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT, 0 },
        { "PRESENT->COLOR (acquire)", PRESENT, COLOR, CAO, 0, CAO, CW },
        // A program's own colour target, and the core's MSAA image at the
        // first open of a frame (formerly SharedColorBarrier, same masks).
        { "UNDEFINED->COLOR", UNDEF, COLOR, CAO, CW, CAO, CRW },
        // Screen pass reopen (frame target, MSAA image) and the readback.
        { "COLOR->COLOR", COLOR, COLOR, CAO, CW, CAO, CRW },
        { "COLOR->TRANSFER_SRC", COLOR, TSRC, CAO, CW, XFER, TR },
        { "TRANSFER_SRC->COLOR", TSRC, COLOR, XFER, 0, CAO, CRW },
        // HDR encode: the scene image becomes the encode's input.
        { "COLOR->SHADER_READ", COLOR, READ, CAO, CW, SHADERS, SR },
        // Screen depth: first open and reopen.
        { "UNDEFINED->DS", UNDEF, DS, TESTS, DW, TESTS, DRW },
        { "DS->DS", DS, DS, TESTS, DW, TESTS, DRW },
        // Texture upload, update and mip cascade.
        { "UNDEFINED->TRANSFER_DST", UNDEF, TDST, XFER, TW, XFER, TW },
        { "SHADER_READ->TRANSFER_DST", READ, TDST, SHADERS, 0, XFER, TW },
        { "TRANSFER_DST->TRANSFER_SRC", TDST, TSRC, XFER, TW, XFER, TR },
        { "TRANSFER_SRC->SHADER_READ", TSRC, READ, XFER, 0, SHADERS, SR },
        { "TRANSFER_DST->SHADER_READ", TDST, READ, XFER, TW, SHADERS, SR },
        { "SHADER_READ->TRANSFER_SRC", READ, TSRC, SHADERS, 0, XFER, TR },
    };

    VkContext ctx;
    ctx.vkCmdPipelineBarrier2_ = CaptureBarrier;
    VkCommandBuffer cmd = (VkCommandBuffer)(uintptr_t)0x10;
    VkImage image = (VkImage)(uintptr_t)0x20;
    for (const MaskRow& r : rows) {
        const VkImageAspectFlags aspect = r.to == DS ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT;
        g_barrierCalls = 0;
        g_barrier = VkImageMemoryBarrier2{};
        VK_CmdImageBarrier(ctx, cmd, image, aspect, r.from, r.to, 2, 3);
        CHECK(BarrierIs(r, image, aspect, 2, 3));
    }

    // The core's first use of an acquired swapchain image (frame target and
    // HDR encode): the exact acquire masks of LESSONS.md item 2.
    const MaskRow acquire = { "swapchain acquire (internal)", UNDEF, COLOR, CAO, 0, CAO, CW };
    g_barrierCalls = 0;
    g_barrier = VkImageMemoryBarrier2{};
    VkInternal_CmdSwapchainAcquireBarrier(ctx, cmd, image);
    CHECK(BarrierIs(acquire, image, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1));

    // Nothing is recorded for a null command buffer or image, or with
    // UNDEFINED as the new layout.
    g_barrierCalls = 0;
    VK_CmdImageBarrier(ctx, VK_NULL_HANDLE, image, VK_IMAGE_ASPECT_COLOR_BIT, UNDEF, COLOR, 0, 1);
    VK_CmdImageBarrier(ctx, cmd, VK_NULL_HANDLE, VK_IMAGE_ASPECT_COLOR_BIT, UNDEF, COLOR, 0, 1);
    VK_CmdImageBarrier(ctx, cmd, image, VK_IMAGE_ASPECT_COLOR_BIT, COLOR, UNDEF, 0, 1);
    VkInternal_CmdSwapchainAcquireBarrier(ctx, VK_NULL_HANDLE, image);
    CHECK_EQ(g_barrierCalls, 0);
}

// ---------------------------------------------------------------- arena arithmetic

static void arena_align_up()
{
    CHECK_EQ(VkArenaAlignUp(0, 16), 0u);
    CHECK_EQ(VkArenaAlignUp(1, 16), 16u);
    CHECK_EQ(VkArenaAlignUp(16, 16), 16u);
    CHECK_EQ(VkArenaAlignUp(17, 256), 256u);
    CHECK_EQ(VkArenaAlignUp(5, 0), 5u);          // 0 counts as 1
    CHECK_EQ(VkArenaAlignUp(5, 1), 5u);
    CHECK_EQ(VkArenaAlignUp(7, 6), 12u);         // not a power of two
    CHECK_EQ(VkArenaAlignUp(12, 6), 12u);
    // Overflow reports UINT64_MAX instead of wrapping to a small value.
    CHECK(VkArenaAlignUp(UINT64_MAX - 3, 16) == UINT64_MAX);
    CHECK(VkArenaAlignUp(UINT64_MAX - 1, 12) == UINT64_MAX);
}

static void arena_fits()
{
    VkDeviceSize start = 99;
    CHECK(VkArenaFits(0, 64, 64, 1, start));
    CHECK_EQ(start, 0u);
    CHECK(VkArenaFits(10, 64, 16, 16, start));   // 10 -> 16, ends at 32
    CHECK_EQ(start, 16u);
    CHECK(VkArenaFits(10, 32, 16, 16, start));   // ends exactly at capacity
    CHECK_EQ(start, 16u);
    start = 99;
    CHECK(!VkArenaFits(10, 31, 16, 16, start));  // one byte over
    CHECK_EQ(start, 99u);                        // untouched on failure
    CHECK(!VkArenaFits(60, 64, 8, 16, start));   // the aligned start leaves no room
    CHECK(!VkArenaFits(0, 64, UINT64_MAX, 1, start));              // no overflow
    CHECK(!VkArenaFits(UINT64_MAX - 1, UINT64_MAX, 8, 16, start)); // align overflow
    CHECK(VkArenaFits(64, 64, 0, 1, start));     // zero bytes at the end fit
}

static void arena_growth()
{
    CHECK_EQ(VkArenaGrownCapacity(256, 100), 256u);   // already enough: unchanged
    CHECK_EQ(VkArenaGrownCapacity(256, 257), 512u);
    CHECK_EQ(VkArenaGrownCapacity(256, 1000), 1024u);
    CHECK_EQ(VkArenaGrownCapacity(256, 1024), 1024u);
    CHECK_EQ(VkArenaGrownCapacity(0, 5), 8u);         // 0 starts from 1
    CHECK(VkArenaGrownCapacity(1ull << 62, UINT64_MAX) == 0);   // overflow
}

static void run_all()
{
    arena_align_up();
    arena_fits();
    arena_growth();
    present_strict();
    present_low_latency();
    present_empty();
    present_needs_limiter();
    pipelines_add_find();
    pipelines_duplicate_and_full();
    pipelines_foreach_clear();
    hdr_pq();
    hdr_primaries();
    hdr_soft_limit();
    hdr_levels();
    hdr_tone();
    hdr_pixel();
    hdr_parsing();
    hdr_readback();
    hdr_encode_values();
    barrier_masks();
}

TEST_MAIN()
