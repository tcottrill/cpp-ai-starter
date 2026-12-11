// SPDX-License-Identifier: MIT
// smoke_support.cpp - see smoke_support.h. Platform window operations are the
// only platform-specific code of the smoke test and live at the end of this
// file behind _WIN32.
#include "smoke_support.h"

#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "sys_window.h"
#include "vk_internal.h"   // test hook: the core-owned screen attachments

#include "smoke_shaders/smoke_tri_vert.spv.inc"
#include "smoke_shaders/smoke_tri_frag.spv.inc"
#include "smoke_shaders/smoke_fullscreen_vert.spv.inc"
#include "smoke_shaders/smoke_textured_frag.spv.inc"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include "linux/linux_private.h"
#include "smoke_x11.h"
#endif

namespace smoke {

Options& Opt()
{
    static Options o;
    return o;
}

// ---------------------------------------------------------------- results

namespace {
std::string g_reason;
bool g_failed = false;
bool g_skipped = false;

std::string Format(const char* fmt, va_list ap)
{
    char buf[1024];
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    return buf;
}
} // namespace

void Fail(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    const std::string s = Format(fmt, ap);
    va_end(ap);
    if (!g_failed) {
        g_failed = true;
        g_reason = s;
    } else if (Opt().verbose) {
        std::printf("  (also failed: %s)\n", s.c_str());
    }
}

void Skip(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    const std::string s = Format(fmt, ap);
    va_end(ap);
    if (!g_failed && !g_skipped) {
        g_skipped = true;
        g_reason = s;
    }
}

bool Failed() { return g_failed; }
bool Skipped() { return g_skipped && !g_failed; }
const std::string& Reason() { return g_reason; }

bool Check(bool cond, const char* what)
{
    if (!cond)
        Fail("%s", what);
    return cond;
}

void ReadbackRefused(const VkContext& ctx, const char* what)
{
    if (ctx.swapchainTransferSrc)
        Fail("%s: VK_ReadbackFrameRGBA8 refused (the swapchain has TRANSFER_SRC)", what);
    else
        Skip("the surface does not allow TRANSFER_SRC on swapchain images (no readback)");
}

// ---------------------------------------------------------------- log

namespace {
struct LogLine { int level; bool vk; std::string text; };
std::vector<LogLine> g_log;
int g_moduleErrors = 0;
std::vector<std::string> g_expectedErrors;

bool Expected(const std::string& text)
{
    for (const std::string& n : g_expectedErrors)
        if (text.find(n) != std::string::npos)
            return true;
    return false;
}

void Capture(bool vk, int level, const char* message)
{
    const std::string text = message ? message : "";
    g_log.push_back({ level, vk, text });
    // Validation errors are counted by the context; "vulkan runtime" lines are
    // the loader reporting the machine (another program's broken implicit
    // layer), not this program's use of the API. A forced failure's own error
    // line is expected by the scenario that forced it.
    if (vk && level >= 2 && text.find("validation:") == std::string::npos &&
        text.find("vulkan runtime:") == std::string::npos && !Expected(text))
        ++g_moduleErrors;
    if (Opt().verbose)
        std::printf("  %s[%d] %s\n", vk ? "vk" : "win", level, text.c_str());
}
void (*g_vkLogHook)(int, const char*) = nullptr;

void VkLog(int level, const char* message)
{
    Capture(true, level, message);
    if (g_vkLogHook)
        g_vkLogHook(level, message);
}
void WinLog(int level, const char* message) { Capture(false, level, message); }
} // namespace

void InstallLogCapture()
{
    VK_SetLogCallback(VkLog);
    Window_SetLogCallback(WinLog);
}

int TakeModuleErrors()
{
    const int n = g_moduleErrors;
    g_moduleErrors = 0;
    return n;
}

void DumpLog()
{
    for (const LogLine& l : g_log)
        if (Opt().verbose || (l.level >= 1 && l.text.find("vulkan runtime:") == std::string::npos))
            std::printf("  %s[%d] %s\n", l.vk ? "vk" : "win", l.level, l.text.c_str());
}

void ExpectModuleError(const char* needle)
{
    if (needle && *needle)
        g_expectedErrors.push_back(needle);
}

void SetVkLogHook(void (*hook)(int level, const char* message)) { g_vkLogHook = hook; }

int CountVkLog(const char* needle, int minLevel)
{
    int n = 0;
    for (const LogLine& l : g_log)
        if (l.vk && l.level >= minLevel && l.text.find(needle) != std::string::npos)
            ++n;
    return n;
}

std::string LastVkLog(const char* needle, int minLevel)
{
    for (auto it = g_log.rbegin(); it != g_log.rend(); ++it)
        if (it->vk && it->level >= minLevel && it->text.find(needle) != std::string::npos)
            return it->text;
    return std::string();
}

// ---------------------------------------------------------------- window

namespace {
VkContext* g_resizeTarget = nullptr;
bool g_windowOpen = false;

struct Events : IWindowEvents {
    void OnResize(int, int) override
    {
        if (g_resizeTarget && g_resizeTarget->impl)
            VK_RequestSwapchainRecreate(*g_resizeTarget);
    }
};
Events g_events;

bool FrontAndUncovered();   // platform part, below
bool BackendAsRequested();  // platform part, below
} // namespace

void SetResizeTarget(VkContext* ctx) { g_resizeTarget = ctx; }

double NowMs()
{
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

void PumpFor(int ms)
{
    const double end = NowMs() + ms;
    do {
        GetSystemWindow().PumpEvents();
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    } while (NowMs() < end);
}

void DrawableSize(int& w, int& h)
{
    w = h = 0;
    if (IPresentSurface* p = GetSystemWindow().Presentation())
        p->GetDrawableSize(&w, &h);
}

bool EnsureFront(int ms)
{
    const double end = NowMs() + ms;
    for (;;) {
        GetSystemWindow().PumpEvents();
        if (FrontAndUncovered())
            return true;
        if (NowMs() >= end)
            break;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    Skip("the window could not be brought to the front uncovered (desktop refused focus)");
    return false;
}

bool OpenWindow(int clientW, int clientH, bool requireFront)
{
    WindowConfig cfg;
    cfg.title = "vk_core smoke";
    cfg.nativeClassName = "VkCoreSmoke";
    cfg.clientWidth = clientW;
    cfg.clientHeight = clientH;
    cfg.lockAspect = false;
    cfg.altEnterTogglesFullscreen = false;
    cfg.keepAwakeWhileActive = false;
    cfg.suppressAccessibilityPrompts = false;   // a test must not touch system settings
    if (!GetSystemWindow().Create(cfg, &g_events)) {
        Fail("window Create failed");
        return false;
    }
    g_windowOpen = true;
    if (!BackendAsRequested())
        return false;
    if (!GetSystemWindow().Presentation()) {
        Fail("the window backend has no IPresentSurface");
        return false;
    }
    PumpFor(50);
    return !requireFront || EnsureFront(3000);
}

void CloseWindow()
{
    if (!g_windowOpen)
        return;
    g_resizeTarget = nullptr;
    if (GetSystemWindow().State().minimized && Restore() == PlatOp::Ok)
        WaitMinimized(false, 1000);
    GetSystemWindow().Destroy();
    g_windowOpen = false;
}

bool WaitMinimized(bool minimized, int ms)
{
    const double end = NowMs() + ms;
    for (;;) {
        GetSystemWindow().PumpEvents();
        if (GetSystemWindow().State().minimized == minimized)
            return true;
        if (NowMs() >= end)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

// ---------------------------------------------------------------- context

namespace {
uint32_t g_valErrors = 0;
uint32_t g_valWarnings = 0;
bool g_valCovered = false;

bool LogHas(const char* needle)
{
    for (const LogLine& l : g_log)
        if (l.vk && l.level == 2 && l.text.find(needle) != std::string::npos)
            return true;
    return false;
}
} // namespace

VkInitInfo BaseInfo()
{
    VkInitInfo info;
    info.surface = GetSystemWindow().Presentation();
    info.appName = "vk_core smoke";
    info.validation = Opt().validation;
    return info;
}

bool InitContext(VkContext& ctx, const VkInitInfo& info)
{
    if (VK_Init(ctx, info)) {
        if (ctx.validationEnabled)
            g_valCovered = true;
        return true;
    }
    if (LogHas("Vulkan runtime not found") || LogHas("no Vulkan 1.3 device") ||
        LogHas("Vulkan 1.3 instance not supported"))
        Skip("no Vulkan 1.3 device with a presentable queue");
    else
        Fail("VK_Init failed");
    return false;
}

void ShutdownContext(VkContext& ctx)
{
    if (!ctx.impl)
        return;
    if (g_resizeTarget == &ctx)
        g_resizeTarget = nullptr;
    VK_FlushDeferred(ctx);
    // The screen depth and MSAA images and the HDR scene image belong to the
    // swapchain until VK_Shutdown, which reports anything else still live as
    // an error line (counted by TakeModuleErrors).
    const uint32_t owned = (ctx.impl->screenDepthImage ? 1u : 0u) + (ctx.impl->screenMsaaImage ? 1u : 0u) +
                           (ctx.impl->hdrSceneImage ? 1u : 0u);
    const uint32_t live = VK_DebugLiveAllocationCount(ctx);
    if (live != owned)
        Fail("%u VMA allocations live at shutdown besides the %u swapchain attachments", live - owned, owned);
    VK_Shutdown(ctx);
    g_valErrors += ctx.validationErrorCount;
    g_valWarnings += ctx.validationWarningCount;
}

uint32_t ValidationErrors() { return g_valErrors; }
uint32_t ValidationWarnings() { return g_valWarnings; }
bool ValidationCovered() { return g_valCovered; }

// ---------------------------------------------------------------- renderer

namespace {
struct TriPush { float pos[3][4]; float color[4]; };
static_assert(sizeof(TriPush) == 64, "push constant block of smoke_tri.*");

VkPipeline BuildPipeline(VkContext& ctx, VkShaderModule vs, VkShaderModule fs, VkPipelineLayout layout,
                         const VkPipelineKey& key)
{
    VkPipelineShaderStageCreateInfo st[2]{};
    st[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = vs;
    st[0].pName = "main";
    st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = fs;
    st[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vi{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1;
    vp.scissorCount = 1;
    VkPipelineRasterizationStateCreateInfo rs{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    VkPipelineMultisampleStateCreateInfo ms{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = (VkSampleCountFlagBits)key.samples;
    VkPipelineDepthStencilStateCreateInfo ds{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    if (key.depth != VK_FORMAT_UNDEFINED) {
        ds.depthTestEnable = VK_TRUE;
        ds.depthWriteEnable = VK_TRUE;
        ds.depthCompareOp = VK_COMPARE_OP_LESS;
    }
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    const VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dy{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;

    VkPipelineRenderingCreateInfo pr{ VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
    pr.colorAttachmentCount = 1;
    pr.pColorAttachmentFormats = &key.color;
    pr.depthAttachmentFormat = key.depth;
    pr.stencilAttachmentFormat = VK_FormatHasStencil(key.depth) ? key.depth : VK_FORMAT_UNDEFINED;

    VkGraphicsPipelineCreateInfo gp{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    gp.pNext = &pr;
    gp.stageCount = 2;
    gp.pStages = st;
    gp.pVertexInputState = &vi;
    gp.pInputAssemblyState = &ia;
    gp.pViewportState = &vp;
    gp.pRasterizationState = &rs;
    gp.pMultisampleState = &ms;
    gp.pDepthStencilState = &ds;
    gp.pColorBlendState = &cb;
    gp.pDynamicState = &dy;
    gp.layout = layout;

    VkPipeline p = VK_NULL_HANDLE;
    if (ctx.vkCreateGraphicsPipelines_(ctx.device, ctx.pipelineCache, 1, &gp, nullptr, &p) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return p;
}
} // namespace

bool Renderer::Init(VkContext& ctx)
{
    triVs_ = VK_CreateShaderModule(ctx, smoke_tri_vert_spv, sizeof(smoke_tri_vert_spv));
    triFs_ = VK_CreateShaderModule(ctx, smoke_tri_frag_spv, sizeof(smoke_tri_frag_spv));
    fsVs_ = VK_CreateShaderModule(ctx, smoke_fullscreen_vert_spv, sizeof(smoke_fullscreen_vert_spv));
    texFs_ = VK_CreateShaderModule(ctx, smoke_textured_frag_spv, sizeof(smoke_textured_frag_spv));
    if (!triVs_ || !triFs_ || !fsVs_ || !texFs_) {
        Fail("smoke shader modules");
        return false;
    }

    VkDescriptorSetLayoutBinding b{};
    b.binding = 0;
    b.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b.descriptorCount = 1;
    b.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo dl{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    dl.bindingCount = 1;
    dl.pBindings = &b;
    if (ctx.vkCreateDescriptorSetLayout_(ctx.device, &dl, nullptr, &texSetLayout_) != VK_SUCCESS) {
        texSetLayout_ = VK_NULL_HANDLE;
        Fail("descriptor set layout");
        return false;
    }

    VkPushConstantRange pc{ VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(TriPush) };
    VkPipelineLayoutCreateInfo pl{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pl.pushConstantRangeCount = 1;
    pl.pPushConstantRanges = &pc;
    if (ctx.vkCreatePipelineLayout_(ctx.device, &pl, nullptr, &triLayout_) != VK_SUCCESS) {
        triLayout_ = VK_NULL_HANDLE;
        Fail("pipeline layout");
        return false;
    }
    VkPipelineLayoutCreateInfo tl{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    tl.setLayoutCount = 1;
    tl.pSetLayouts = &texSetLayout_;
    if (ctx.vkCreatePipelineLayout_(ctx.device, &tl, nullptr, &texLayout_) != VK_SUCCESS) {
        texLayout_ = VK_NULL_HANDLE;
        Fail("pipeline layout");
        return false;
    }

    VkDescriptorPoolSize ps{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 };
    VkDescriptorPoolCreateInfo dp{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    dp.maxSets = 1;
    dp.poolSizeCount = 1;
    dp.pPoolSizes = &ps;
    if (ctx.vkCreateDescriptorPool_(ctx.device, &dp, nullptr, &pool_) != VK_SUCCESS) {
        pool_ = VK_NULL_HANDLE;
        Fail("descriptor pool");
        return false;
    }
    VkDescriptorSetAllocateInfo da{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    da.descriptorPool = pool_;
    da.descriptorSetCount = 1;
    da.pSetLayouts = &texSetLayout_;
    if (ctx.vkAllocateDescriptorSets_(ctx.device, &da, &texSet_) != VK_SUCCESS) {
        texSet_ = VK_NULL_HANDLE;
        Fail("descriptor set");
        return false;
    }
    return true;
}

void Renderer::Shutdown(VkContext& ctx)
{
    if (!ctx.device)
        return;
    ctx.vkDeviceWaitIdle_(ctx.device);
    auto destroy = [&](VkPipeline p) { ctx.vkDestroyPipeline_(ctx.device, p, nullptr); };
    tri_.ForEach(destroy);
    tex_.ForEach(destroy);
    tri_.Clear();
    tex_.Clear();
    if (pool_) ctx.vkDestroyDescriptorPool_(ctx.device, pool_, nullptr);
    if (triLayout_) ctx.vkDestroyPipelineLayout_(ctx.device, triLayout_, nullptr);
    if (texLayout_) ctx.vkDestroyPipelineLayout_(ctx.device, texLayout_, nullptr);
    if (texSetLayout_) ctx.vkDestroyDescriptorSetLayout_(ctx.device, texSetLayout_, nullptr);
    for (VkShaderModule m : { triVs_, triFs_, fsVs_, texFs_ })
        if (m) ctx.vkDestroyShaderModule_(ctx.device, m, nullptr);
    *this = Renderer{};
}

VkPipeline Renderer::PipelineFor(VkContext& ctx, bool textured)
{
    const VkPipelineKey key = VK_ActivePipelineKey(ctx);
    if (key.color == VK_FORMAT_UNDEFINED || key.samples == 0) {
        Fail("draw recorded outside a pass (VK_ActivePipelineKey is empty)");
        return VK_NULL_HANDLE;
    }
    VkFormatPipelines& table = textured ? tex_ : tri_;
    VkPipeline p = table.Find(key);
    if (p)
        return p;
    p = textured ? BuildPipeline(ctx, fsVs_, texFs_, texLayout_, key)
                 : BuildPipeline(ctx, triVs_, triFs_, triLayout_, key);
    if (!p || !table.Add(key, p)) {
        if (p) ctx.vkDestroyPipeline_(ctx.device, p, nullptr);
        Fail("pipeline for format %d, depth %d, %u samples", (int)key.color, (int)key.depth, key.samples);
        return VK_NULL_HANDLE;
    }
    return p;
}

void Renderer::SetRect(VkContext& ctx, VkCommandBuffer cmd, float x, float y, float w, float h)
{
    VkViewport v{ x, y, w, h, 0.0f, 1.0f };
    ctx.vkCmdSetViewport_(cmd, 0, 1, &v);
    VkRect2D s{ { (int32_t)x, (int32_t)y }, { (uint32_t)w, (uint32_t)h } };
    ctx.vkCmdSetScissor_(cmd, 0, 1, &s);
}

void Renderer::DrawTri(VkContext& ctx, VkCommandBuffer cmd, const float pos[3][3], const float color[4])
{
    VkPipeline p = PipelineFor(ctx, false);
    if (!p)
        return;
    TriPush pc{};
    for (int i = 0; i < 3; ++i) {
        pc.pos[i][0] = pos[i][0];
        pc.pos[i][1] = pos[i][1];
        pc.pos[i][2] = pos[i][2];
        pc.pos[i][3] = 1.0f;
    }
    std::memcpy(pc.color, color, sizeof(pc.color));
    ctx.vkCmdBindPipeline_(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
    ctx.vkCmdPushConstants_(cmd, triLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
    ctx.vkCmdDraw_(cmd, 3, 1, 0, 0);
}

void Renderer::DrawTextured(VkContext& ctx, VkCommandBuffer cmd, VkImageView view, VkSampler sampler,
                            float x, float y, float w, float h)
{
    if (texSetView_ == VK_NULL_HANDLE) {
        VkDescriptorImageInfo ii{ sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        VkWriteDescriptorSet wr{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        wr.dstSet = texSet_;
        wr.dstBinding = 0;
        wr.descriptorCount = 1;
        wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wr.pImageInfo = &ii;
        ctx.vkUpdateDescriptorSets_(ctx.device, 1, &wr, 0, nullptr);
        texSetView_ = view;
    } else if (texSetView_ != view) {
        Fail("Renderer::DrawTextured takes one texture per renderer");
        return;
    }
    VkPipeline p = PipelineFor(ctx, true);
    if (!p)
        return;
    SetRect(ctx, cmd, x, y, w, h);
    ctx.vkCmdBindPipeline_(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
    ctx.vkCmdBindDescriptorSets_(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, texLayout_, 0, 1, &texSet_, 0, nullptr);
    ctx.vkCmdDraw_(cmd, 3, 1, 0, 0);
}

// ---------------------------------------------------------------- frames

Rgba Image::At(uint32_t x, uint32_t y) const
{
    if (x >= w || y >= h || px.size() < (size_t)w * h * 4)
        return { -1, -1, -1, -1 };
    const uint8_t* p = &px[((size_t)y * w + x) * 4];
    return { p[0], p[1], p[2], p[3] };
}

bool IsSrgb(VkFormat f)
{
    return f == VK_FORMAT_B8G8R8A8_SRGB || f == VK_FORMAT_R8G8B8A8_SRGB;
}

int ExpectedByte(const VkContext& ctx, float c)
{
    float v = c;
    if (IsSrgb(ctx.swapchainFormat))
        v = c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    return (int)std::lround(v * 255.0f);
}

bool Near(const Rgba& p, int r, int g, int b, int tol)
{
    return std::abs(p.r - r) <= tol && std::abs(p.g - g) <= tol && std::abs(p.b - b) <= tol;
}

namespace {
double g_maxFrameCallMs = 0.0;

void NoteCall(double t0)
{
    const double ms = NowMs() - t0;
    if (ms > g_maxFrameCallMs)
        g_maxFrameCallMs = ms;
}
} // namespace

VkFrameStatus TimedBeginFrame(VkContext& ctx, VkFrame& f)
{
    const double t0 = NowMs();
    const VkFrameStatus s = VK_BeginFrame(ctx, f);
    NoteCall(t0);
    return s;
}

VkFrameStatus TimedEndFrame(VkContext& ctx, const VkFrame& f)
{
    const double t0 = NowMs();
    const VkFrameStatus s = VK_EndFrame(ctx, f);
    NoteCall(t0);
    return s;
}

void ResetFrameTiming() { g_maxFrameCallMs = 0.0; }
double MaxFrameCallMs() { return g_maxFrameCallMs; }

bool BeginFrame(VkContext& ctx, VkFrame& f, int maxTries)
{
    for (int i = 0; i < maxTries; ++i) {
        const VkFrameStatus s = TimedBeginFrame(ctx, f);
        if (s == VkFrameStatus::Ok)
            return true;
        if (s == VkFrameStatus::DeviceLost) {
            Fail("VK_BeginFrame: DeviceLost");
            return false;
        }
        PumpFor(5);
    }
    Fail("VK_BeginFrame returned Skipped %d times in a row", maxTries);
    return false;
}

bool EndFrame(VkContext& ctx, const VkFrame& f)
{
    const VkFrameStatus s = TimedEndFrame(ctx, f);
    if (s != VkFrameStatus::Ok) {
        Fail("VK_EndFrame returned %s", s == VkFrameStatus::DeviceLost ? "DeviceLost" : "Skipped");
        return false;
    }
    return true;
}

bool TriangleFrame(VkContext& ctx, Renderer& r, const char* what)
{
    VkFrame f;
    if (!BeginFrame(ctx, f))
        return false;
    VkScreenPassInfo info;
    info.clearColor[0] = 0.0f;
    info.clearColor[1] = 0.0f;
    info.clearColor[2] = 1.0f;
    VK_BeginScreenPass(ctx, f, info);
    const float pos[3][3] = { { -0.6f, -0.6f, 0.5f }, { 0.6f, -0.6f, 0.5f }, { 0.0f, 0.7f, 0.5f } };
    const float red[4] = { 1.0f, 0.0f, 0.0f, 1.0f };
    r.DrawTri(ctx, f.cmd, pos, red);
    VK_EndScreenPass(ctx, f);
    Image img;
    const bool asked = VK_ReadbackFrameRGBA8(ctx, f, img.px, img.w, img.h);
    if (!EndFrame(ctx, f))
        return false;
    if (!asked) {
        ReadbackRefused(ctx, what);
        return false;
    }
    if (img.w != ctx.swapchainExtent.width || img.h != ctx.swapchainExtent.height || img.px.empty()) {
        Fail("%s: readback %ux%u (%zu bytes), swapchain %ux%u", what, img.w, img.h, img.px.size(),
             ctx.swapchainExtent.width, ctx.swapchainExtent.height);
        return false;
    }
    const Rgba c = img.At(img.w / 2, img.h / 2);
    const Rgba k = img.At(2, 2);
    if (!Near(c, 255, 0, 0, 2) || !Near(k, 0, 0, 255, 2)) {
        Fail("%s: centre (%d,%d,%d) want red, corner (%d,%d,%d) want blue", what,
             c.r, c.g, c.b, k.r, k.g, k.b);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- platform

#ifdef _WIN32

namespace {
HWND Hwnd() { return static_cast<HWND>(GetSystemWindow().NativeHandle()); }

bool PointIsOurs(HWND hwnd, int x, int y)
{
    POINT p{ x, y };
    ClientToScreen(hwnd, &p);
    if (!MonitorFromPoint(p, MONITOR_DEFAULTTONULL))
        return false;
    HWND at = WindowFromPoint(p);
    return at == hwnd || (at && IsChild(hwnd, at));
}

// Readback compares pixels of the swapchain image; a swapchain made with
// clipped = VK_TRUE may skip rendering where another window covers ours, so
// the window must be in front and its whole client area visible.
bool FrontAndUncovered()
{
    HWND hwnd = Hwnd();
    if (!hwnd || IsIconic(hwnd))
        return false;
    if (GetForegroundWindow() != hwnd) {
        static double lastTry = 0;
        if (NowMs() - lastTry > 250) {
            lastTry = NowMs();
            SetForegroundWindow(hwnd);
        }
        return false;
    }
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int w = rc.right, h = rc.bottom;
    if (w <= 4 || h <= 4)
        return false;
    return PointIsOurs(hwnd, 2, 2) && PointIsOurs(hwnd, w - 3, 2) && PointIsOurs(hwnd, 2, h - 3) &&
           PointIsOurs(hwnd, w - 3, h - 3) && PointIsOurs(hwnd, w / 2, h / 2);
}

bool BackendAsRequested() { return true; }   // one backend on Windows
} // namespace

PlatOp SetClientSize(int w, int h)
{
    HWND hwnd = Hwnd();
    RECT wr{}, cr{};
    if (!hwnd || !GetWindowRect(hwnd, &wr) || !GetClientRect(hwnd, &cr))
        return PlatOp::Failed;
    const int dw = (wr.right - wr.left) - cr.right;
    const int dh = (wr.bottom - wr.top) - cr.bottom;
    if (!SetWindowPos(hwnd, nullptr, 0, 0, w + dw, h + dh, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE))
        return PlatOp::Failed;
    return PlatOp::Ok;
}

PlatOp Minimize()
{
    HWND hwnd = Hwnd();
    if (!hwnd)
        return PlatOp::Failed;
    ShowWindow(hwnd, SW_MINIMIZE);
    return PlatOp::Ok;
}

PlatOp Restore()
{
    HWND hwnd = Hwnd();
    if (!hwnd)
        return PlatOp::Failed;
    ShowWindow(hwnd, SW_RESTORE);
    return PlatOp::Ok;
}

#else

namespace {
// Wayland and many X11 window managers decide focus themselves; the state the
// window reports is all a test can check.
bool FrontAndUncovered() { return GetSystemWindow().State().focused && !GetSystemWindow().State().minimized; }

// build_and_run_linux.sh runs every scenario once per backend through
// SHARED_WINDOW_BACKEND. The window module falls back to X11 when Wayland is
// not built in or no compositor answers, which would silently turn the
// Wayland run into a second X11 run; a run that did not get the backend it
// asked for says so and SKIPs.
bool BackendAsRequested()
{
    const char* want = std::getenv("SHARED_WINDOW_BACKEND");
    if (!want)
        return true;
    const LinuxBackend got = LinuxWindow_ActiveBackend();
    if (std::strcmp(want, "wayland") == 0 && got != LinuxBackend::Wayland) {
        Skip("platform: SHARED_WINDOW_BACKEND=wayland but the window module made an X11 window "
             "(Wayland backend not built, or no compositor)");
        return false;
    }
    if (std::strcmp(want, "x11") == 0 && got != LinuxBackend::X11) {
        Skip("platform: SHARED_WINDOW_BACKEND=x11 but the window module did not make an X11 window");
        return false;
    }
    return true;
}
} // namespace

PlatOp SetClientSize(int w, int h)
{
    return LinuxWindow_RequestClientSize(w, h) ? PlatOp::Ok : PlatOp::Failed;
}

// Neither sys_window.h nor linux_private.h has a minimize or restore request.
// On X11 the test asks the X server itself (smoke_x11.cpp) on the module's
// Display and Window. On Wayland there is no way: the window module exposes
// no xdg_toplevel, and xdg-shell has set_minimized but nothing that restores.
// An Unsupported answer has already recorded the precise SKIP reason (the
// first Skip wins over the scenario's generic one).
namespace {
bool OnX11(void*& dpy, unsigned long& win)
{
    dpy = LinuxWindow_X11Display();
    win = LinuxWindow_X11Window();
    return LinuxWindow_ActiveBackend() == LinuxBackend::X11 && dpy && win;
}

// Pumps until the window manager's WM_STATE says iconic (or not).
bool WaitX11Iconic(void* dpy, unsigned long win, bool iconic, int ms)
{
    const double end = NowMs() + ms;
    for (;;) {
        GetSystemWindow().PumpEvents();
        if (X11IsIconic(dpy, win) == iconic)
            return true;
        if (NowMs() >= end)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}
} // namespace

PlatOp Minimize()
{
    void* dpy = nullptr;
    unsigned long win = 0;
    if (!OnX11(dpy, win)) {
        Skip("Wayland: a client cannot minimize or restore itself through the window module");
        return PlatOp::Unsupported;
    }
    if (!X11Iconify(dpy, win))
        return PlatOp::Failed;
    if (!WaitX11Iconic(dpy, win, true, 2000)) {
        // Measured on WSLg (Weston's XWayland window manager): the request is
        // answered with configure and property events, but the window stays
        // mapped in NormalState with no _NET_WM_STATE_HIDDEN.
        Skip("X11: the window manager did not iconify the window (WM_STATE not IconicState after 2 s)");
        return PlatOp::Unsupported;
    }
    return PlatOp::Ok;
}

PlatOp Restore()
{
    void* dpy = nullptr;
    unsigned long win = 0;
    if (!OnX11(dpy, win))
        return PlatOp::Unsupported;
    if (!X11Restore(dpy, win))
        return PlatOp::Failed;
    return WaitX11Iconic(dpy, win, false, 2000) ? PlatOp::Ok : PlatOp::Failed;
}

#endif

} // namespace smoke
