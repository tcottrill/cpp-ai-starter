// SPDX-License-Identifier: MIT
// GPU test for vk_pipeline_variants.h without a window: a headless vk_core
// context builds real pipelines (vertex shader only, rasterizer discard, so no
// fragment shader or render target is needed), and the VKX_* helpers build,
// look up, remember and forget them.
//
// Prints "SKIP: <reason>" and exits 0 when the machine has no Vulkan 1.3
// device. sys_log is replaced by the stub below, which records every line.
//
// Not covered: a pipeline that the driver refuses to build. Nothing here forces
// one; the failure memory is reached through a key that does not fit in the
// 8-entry table (the same code path as a refused build) and through
// VKX_MarkKeyFailed directly.
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "microtest.h"
#include "vk_core.h"
#include "vk_pipeline_variants.h"
#include "smoke_shaders/test_trivial_vert.spv.inc"

// ---------------------------------------------------------------- log stub

struct Line { Log::Level level; std::string text; };
static std::vector<Line> g_lines;

namespace Log {
void write(Level level, const char*, const char*, int, const char* format, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, format);
    std::vsnprintf(buf, sizeof(buf), format, ap);
    va_end(ap);
    g_lines.push_back({ level, buf });
}
}

static int CountLines(Log::Level level, const char* needle)
{
    int n = 0;
    for (const Line& l : g_lines)
        if (l.level == level && l.text.find(needle) != std::string::npos)
            ++n;
    return n;
}

// vk_core's own log goes to stdout only when something is wrong.
static void CoreLog(int level, const char* message)
{
    if (level >= 1)
        std::printf("  vk_core log[%d] %s\n", level, message ? message : "");
}

// ---------------------------------------------------------------- fixture

// A graphics pipeline create info that draws nothing: one vertex shader,
// rasterizer discard, an empty layout, dynamic rendering with one colour
// attachment (the helper overwrites the formats and the sample count).
struct Base
{
    VkShaderModule vs = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipelineShaderStageCreateInfo stage{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
    VkPipelineVertexInputStateCreateInfo vi{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    VkPipelineRasterizationStateCreateInfo rs{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    VkPipelineMultisampleStateCreateInfo ms{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    VkFormat color = VK_FORMAT_R8G8B8A8_UNORM;
    VkPipelineRenderingCreateInfo rendering{ VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
    VkGraphicsPipelineCreateInfo info{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };

    bool Init(VkContext& ctx)
    {
        vs = VK_CreateShaderModule(ctx, test_trivial_vert_spv, sizeof(test_trivial_vert_spv));
        VkPipelineLayoutCreateInfo li{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        if (!vs || ctx.vkCreatePipelineLayout_(ctx.device, &li, nullptr, &layout) != VK_SUCCESS)
            return false;
        stage.stage = VK_SHADER_STAGE_VERTEX_BIT;
        stage.module = vs;
        stage.pName = "main";
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        rs.rasterizerDiscardEnable = VK_TRUE;
        rs.lineWidth = 1.0f;
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachmentFormats = &color;
        info.pNext = &rendering;
        info.stageCount = 1;
        info.pStages = &stage;
        info.pVertexInputState = &vi;
        info.pInputAssemblyState = &ia;
        info.pRasterizationState = &rs;
        info.pMultisampleState = &ms;
        info.layout = layout;
        return true;
    }
    void Destroy(VkContext& ctx)
    {
        if (layout) ctx.vkDestroyPipelineLayout_(ctx.device, layout, nullptr);
        if (vs) ctx.vkDestroyShaderModule_(ctx.device, vs, nullptr);
        vs = VK_NULL_HANDLE;
        layout = VK_NULL_HANDLE;
    }
};

static uint32_t CountPipelines(const VkFormatPipelines& t)
{
    uint32_t n = 0;
    t.ForEach([&n](VkPipeline) { ++n; });
    return n;
}

static void Shutdown(VkContext& ctx)
{
    VK_FlushDeferred(ctx);
    VK_Shutdown(ctx);
}

// ---------------------------------------------------------------- tests

static const VkPipelineKey kSdr   { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_UNDEFINED, 1u };
static const VkPipelineKey kHdr   { VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_UNDEFINED, 1u };
static const VkPipelineKey kDepth { VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_D32_SFLOAT, 1u };

static void Build(VkContext& ctx, Base& base)
{
    // Three keys: two creations and a lookup of each, plus an absent key.
    VkFormatPipelines t;
    const VkPipelineKey keys[3] = { kSdr, kHdr, kDepth };
    CHECK_EQ(VKX_CreatePipelineVariants(ctx, base.info, keys, 3, t, "test"), VK_SUCCESS);
    CHECK_EQ(CountPipelines(t), 3u);
    VkPipeline a = t.Find(kSdr), b = t.Find(kHdr), c = t.Find(kDepth);
    CHECK(a != VK_NULL_HANDLE && b != VK_NULL_HANDLE && c != VK_NULL_HANDLE);
    CHECK(a != b && b != c && a != c);
    CHECK(t.Find(VkPipelineKey{ VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_UNDEFINED, 4u }) == VK_NULL_HANDLE);
    CHECK(!VKX_Empty(t));

    // A key already present is skipped, not built twice.
    CHECK_EQ(VKX_CreatePipelineVariants(ctx, base.info, keys, 3, t, "test"), VK_SUCCESS);
    CHECK_EQ(CountPipelines(t), 3u);
    CHECK(t.Find(kSdr) == a);

    // The pass-open lookups: no pass, a matching pass, a pass with no variant.
    CHECK(VKX_ForActivePass(ctx, t) == VK_NULL_HANDLE);
    bool noPass = false;
    CHECK(!VKX_PassOpen(ctx, "test", noPass));
    CHECK(noPass);
    CHECK_EQ(CountLines(Log::Level::Error, "no render pass open"), 1);
    CHECK(!VKX_PassOpen(ctx, "test", noPass));   // logged once per flag
    CHECK_EQ(CountLines(Log::Level::Error, "no render pass open"), 1);

    ctx.activeColorFormat = kHdr.color;
    ctx.activeDepthFormat = kHdr.depth;
    ctx.activeSamples = kHdr.samples;
    CHECK(VKX_ForActivePass(ctx, t) == b);
    bool miss = false;
    CHECK(VKX_ForActivePassLogged(ctx, t, "test", miss) == b);
    CHECK(!miss);
    ctx.activeColorFormat = VK_FORMAT_R8_UNORM;
    CHECK(VKX_ForActivePass(ctx, t) == VK_NULL_HANDLE);
    CHECK(VKX_ForActivePassLogged(ctx, t, "test", miss) == VK_NULL_HANDLE);
    CHECK(miss);
    CHECK_EQ(CountLines(Log::Level::Error, "draws skipped"), 1);
    CHECK(VKX_ForActivePassLogged(ctx, t, "test", miss) == VK_NULL_HANDLE);
    CHECK_EQ(CountLines(Log::Level::Error, "draws skipped"), 1);

    // The pair check.
    bool pair = false;
    CHECK(VKX_PairComplete(ctx, a, b, "test", pair));
    CHECK(!VKX_PairComplete(ctx, a, VK_NULL_HANDLE, "test", pair));
    CHECK(pair);
    CHECK_EQ(CountLines(Log::Level::Error, "only one pipeline of the pair"), 1);

    // VKX_DestroyAll empties the table.
    VKX_DestroyAll(ctx, t);
    CHECK(VKX_Empty(t));
    CHECK(t.Find(kSdr) == VK_NULL_HANDLE);
    ctx.activeColorFormat = VK_FORMAT_UNDEFINED;
    ctx.activeDepthFormat = VK_FORMAT_UNDEFINED;
    ctx.activeSamples = 0;
}

static void ScreenKeys(VkContext& ctx)
{
    ctx.sdrFormat = VK_FORMAT_B8G8R8A8_UNORM;   // headless leaves it UNDEFINED
    VkPipelineKey k[2];
    CHECK_EQ(VKX_ScreenKeys(ctx, k), 2u);
    CHECK(k[0] == (VkPipelineKey{ VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_UNDEFINED, 1u }));
    CHECK(k[1] == (VkPipelineKey{ kVkHdrSceneFormat, VK_FORMAT_UNDEFINED, 1u }));
    VkPipelineKey w[2];
    CHECK_EQ(VKX_PrewarmKeys(ctx, w), 2u);
    CHECK(w[0] == k[0] && w[1] == k[1]);
    ctx.sdrFormat = VK_FORMAT_UNDEFINED;
}

// A pass nobody predicted: VKX_PipelineForActivePass builds the variant on the
// spot through the callback and logs one info line; the second call finds it.
static void LazyBuild(VkContext& ctx, Base& base)
{
    g_lines.clear();
    VkFormatPipelines t;
    const VkPipelineKey first[1] = { kSdr };
    CHECK_EQ(VKX_CreatePipelineVariants(ctx, base.info, first, 1, t, "lazy"), VK_SUCCESS);

    bool noPass = false;
    int builds = 0;
    auto build = [&](const VkPipelineKey* keys, uint32_t n) {
        ++builds;
        return VKX_CreatePipelineVariants(ctx, base.info, keys, n, t, "lazy");
    };

    // No pass open: null, no build.
    CHECK(VKX_PipelineForActivePass(ctx, t, "lazy", noPass, build) == VK_NULL_HANDLE);
    CHECK_EQ(builds, 0);

    ctx.activeColorFormat = kSdr.color;
    ctx.activeDepthFormat = kSdr.depth;
    ctx.activeSamples = kSdr.samples;
    VkPipeline p = VKX_PipelineForActivePass(ctx, t, "lazy", noPass, build);
    CHECK(p != VK_NULL_HANDLE && p == t.Find(kSdr));
    CHECK_EQ(builds, 0);                                          // prewarmed: no build
    CHECK_EQ(CountLines(Log::Level::Info, "created mid-frame"), 0);

    ctx.activeColorFormat = kDepth.color;
    ctx.activeDepthFormat = kDepth.depth;
    p = VKX_PipelineForActivePass(ctx, t, "lazy", noPass, build);
    CHECK(p != VK_NULL_HANDLE && p == t.Find(kDepth));
    CHECK_EQ(builds, 1);
    CHECK_EQ(CountLines(Log::Level::Info, "created mid-frame"), 1);
    CHECK(VKX_PipelineForActivePass(ctx, t, "lazy", noPass, build) == p);
    CHECK_EQ(builds, 1);                                          // now found, not rebuilt

    // A build that adds nothing: the key is recorded as failed, logged once,
    // and never built again.
    ctx.activeColorFormat = VK_FORMAT_R8_UNORM;
    ctx.activeDepthFormat = VK_FORMAT_UNDEFINED;
    int nothing = 0;
    auto buildNothing = [&](const VkPipelineKey*, uint32_t) { ++nothing; return VK_ERROR_INITIALIZATION_FAILED; };
    const VkPipelineKey r8{ VK_FORMAT_R8_UNORM, VK_FORMAT_UNDEFINED, 1u };
    CHECK(VKX_PipelineForActivePass(ctx, t, "lazy", noPass, buildNothing) == VK_NULL_HANDLE);
    CHECK_EQ(nothing, 1);
    CHECK(VKX_KeyFailed(t, r8));
    CHECK_EQ(CountLines(Log::Level::Error, "no pipeline for color format"), 1);
    CHECK(VKX_PipelineForActivePass(ctx, t, "lazy", noPass, buildNothing) == VK_NULL_HANDLE);
    CHECK_EQ(nothing, 1);                                         // failed key: no second build
    CHECK_EQ(CountLines(Log::Level::Error, "no pipeline for color format"), 1);

    VKX_DestroyAll(ctx, t);
    CHECK(!VKX_KeyFailed(t, r8));                                 // DestroyAll forgets failed keys
    ctx.activeColorFormat = VK_FORMAT_UNDEFINED;
    ctx.activeDepthFormat = VK_FORMAT_UNDEFINED;
    ctx.activeSamples = 0;
}

// The failure memory, without a driver failure.
static void FailureMemory(VkContext& ctx, Base& base)
{
    g_lines.clear();

    // Marked by hand: logged once, skipped by CreatePipelineVariants.
    {
        VkFormatPipelines t;
        VKX_MarkKeyFailed(t, kHdr, "mem");
        VKX_MarkKeyFailed(t, kHdr, "mem");
        CHECK(VKX_KeyFailed(t, kHdr));
        CHECK(!VKX_KeyFailed(t, kSdr));
        CHECK_EQ(CountLines(Log::Level::Error, "no pipeline for color format"), 1);
        const VkPipelineKey keys[2] = { kSdr, kHdr };
        CHECK_EQ(VKX_CreatePipelineVariants(ctx, base.info, keys, 2, t, "mem"), VK_SUCCESS);
        CHECK(t.Find(kSdr) != VK_NULL_HANDLE);
        CHECK(t.Find(kHdr) == VK_NULL_HANDLE);                    // skipped, not built
        // A failed required (first) key is a failure of the call.
        VkFormatPipelines u;
        VKX_MarkKeyFailed(u, kSdr, "mem");
        CHECK_EQ(VKX_CreatePipelineVariants(ctx, base.info, keys, 2, u, "mem"), VK_ERROR_INITIALIZATION_FAILED);
        // The two tables do not share entries.
        CHECK(!VKX_KeyFailed(t, kSdr));
        VKX_DestroyAll(ctx, t);
        CHECK(!VKX_KeyFailed(t, kHdr));
        CHECK(VKX_KeyFailed(u, kSdr));
        VKX_ForgetTable(u);
        CHECK(!VKX_KeyFailed(u, kSdr));
    }

    // A key that does not fit in the table: nine formats, the table holds
    // eight. The ninth is logged and recorded; the call still succeeds.
    {
        g_lines.clear();
        const VkFormat formats[9] = {
            VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB,
            VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R8_UNORM,
            VK_FORMAT_R8G8_UNORM, VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_FORMAT_R32G32B32A32_SFLOAT };
        VkPipelineKey keys[9];
        for (int i = 0; i < 9; ++i)
            keys[i] = VkPipelineKey{ formats[i], VK_FORMAT_UNDEFINED, 1u };
        VkFormatPipelines t;
        CHECK_EQ(VKX_CreatePipelineVariants(ctx, base.info, keys, 9, t, "full"), VK_SUCCESS);
        CHECK_EQ(CountPipelines(t), (uint32_t)VkFormatPipelines::kMax);
        CHECK(t.Find(keys[8]) == VK_NULL_HANDLE);
        CHECK(VKX_KeyFailed(t, keys[8]));
        CHECK_EQ(CountLines(Log::Level::Error, "table full"), 1);
        // The next call does not build it again.
        const size_t before = g_lines.size();
        CHECK_EQ(VKX_CreatePipelineVariants(ctx, base.info, keys, 9, t, "full"), VK_SUCCESS);
        CHECK_EQ(g_lines.size(), before);
        VKX_DestroyAll(ctx, t);
        CHECK(!VKX_KeyFailed(t, keys[8]));
    }

    // A create info the helper refuses: logged, fails.
    {
        g_lines.clear();
        VkFormatPipelines t;
        VkGraphicsPipelineCreateInfo bad = base.info;
        bad.pNext = nullptr;
        const VkPipelineKey keys[1] = { kSdr };
        CHECK_EQ(VKX_CreatePipelineVariants(ctx, bad, keys, 1, t, "bad"), VK_ERROR_INITIALIZATION_FAILED);
        CHECK_EQ(CountLines(Log::Level::Error, "no single-attachment rendering info"), 1);
        CHECK(VKX_Empty(t));
    }
}

static void run_all()
{
    VK_SetLogCallback(CoreLog);
    VkContext ctx;
    VkInitInfo init;
    init.appName = "vk_pipeline_variants tests";
    if (!VK_Init(ctx, init)) {
        std::printf("SKIP: no Vulkan 1.3 device\n");
        return;
    }
    Base base;
    CHECK(base.Init(ctx));
    if (base.vs && base.layout) {
        Build(ctx, base);
        ScreenKeys(ctx);
        LazyBuild(ctx, base);
        FailureMemory(ctx, base);
    }
    base.Destroy(ctx);
    Shutdown(ctx);
    CHECK_EQ(g_vkxFailedKeyCount, 0u);   // every table was destroyed or forgotten
}

TEST_MAIN()
