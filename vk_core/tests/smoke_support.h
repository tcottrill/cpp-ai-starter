// SPDX-License-Identifier: MIT
// smoke_support.h - the harness of the windowed smoke test: result recording,
// log capture, the window and its platform operations, context setup with
// the leak and validation tallies, a tiny renderer with the embedded smoke
// shaders, and frame/readback helpers. The scenarios are in smoke_main.cpp
// and smoke_scenarios_port.cpp.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "vk_core.h"

namespace smoke {

// Exit codes: the scenario runner's contract with build_and_run.bat.
enum : int { kExitPass = 0, kExitFail = 1, kExitSkip = 77 };

struct Options {
    bool validation = false;   // --validation
    bool verbose = false;      // --verbose: print every log line as it arrives
};
Options& Opt();

// ---------------------------------------------------------------- results
// The first Fail wins and later ones are logged only with --verbose; Skip is
// only kept when nothing failed.
#if defined(__GNUC__) || defined(__clang__)
void Fail(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void Skip(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
#else
void Fail(const char* fmt, ...);
void Skip(const char* fmt, ...);
#endif
bool Failed();
bool Skipped();
const std::string& Reason();
// Records a failure when cond is false. Returns cond.
bool Check(bool cond, const char* what);
// VK_ReadbackFrameRGBA8 returned false. The only allowed SKIP is a surface
// without TRANSFER_SRC; any other refusal (format, no frame, buffer) is a
// Fail, so a pixel check can never be skipped silently. Every scenario uses
// this instead of deciding itself.
void ReadbackRefused(const VkContext& ctx, const char* what);

// ---------------------------------------------------------------- log
void InstallLogCapture();
// vk_core error lines (level 2) since the last call, then forgets them.
// Validation errors are counted separately (ctx.validationErrorCount).
int  TakeModuleErrors();
void DumpLog();     // every captured line, for a failing run
// vk_core lines of at least minLevel whose text contains needle.
int  CountVkLog(const char* needle, int minLevel);
// The text of the last vk_core line of at least minLevel that contains
// needle; empty when there is none.
std::string LastVkLog(const char* needle, int minLevel);
// A scenario that forces a failure expects the module to log it as an error.
// An error line containing one of these needles is not counted by
// TakeModuleErrors (it is still captured and counted by CountVkLog). Keep the
// needles exact: any other error line still fails the run.
void ExpectModuleError(const char* needle);
// Called with every vk_core line right after it is captured (null removes
// it). The module calls the log callback synchronously from inside its
// functions, so a scenario can use this to call back into the module from
// there, as a program's window callback might during a frame call.
void SetVkLogHook(void (*hook)(int level, const char* message));

// ---------------------------------------------------------------- window
// Opens the one window (640 x 360 unless asked), brings it to the front and
// checks that nothing covers it. False with Skip (no focus, covered) or Fail.
bool OpenWindow(int clientW = 640, int clientH = 360, bool requireFront = true);
void CloseWindow();          // restores a minimized window first; safe to repeat
void PumpFor(int ms);        // pumps window events for about ms milliseconds
void DrawableSize(int& w, int& h);
double NowMs();

// Platform window operations, kept here so smoke_main.cpp stays portable.
enum class PlatOp { Ok, Unsupported, Failed };
PlatOp SetClientSize(int w, int h);
PlatOp Minimize();
PlatOp Restore();
// Waits (pumping) until the window's minimized state is `minimized`.
bool WaitMinimized(bool minimized, int ms);
// Front and uncovered again (after a restore or a resize). Skip when not.
bool EnsureFront(int ms);

// The scenario's VkContext reacts to OnResize with VK_RequestSwapchainRecreate.
void SetResizeTarget(VkContext* ctx);

// ---------------------------------------------------------------- context
VkInitInfo BaseInfo();               // the window's surface, --validation
bool InitContext(VkContext& ctx, const VkInitInfo& info);   // Fail on false
// Flushes deferred objects, checks VMA holds no allocation, shuts down and
// adds the validation tallies.
void ShutdownContext(VkContext& ctx);
uint32_t ValidationErrors();
uint32_t ValidationWarnings();
bool ValidationCovered();            // some context had the layer and messenger

// ---------------------------------------------------------------- renderer
struct Renderer {
    bool Init(VkContext& ctx);
    void Shutdown(VkContext& ctx);   // waits for the device first

    // A triangle with clip-space corners (x, y, depth) in one flat colour.
    void DrawTri(VkContext& ctx, VkCommandBuffer cmd, const float pos[3][3], const float color[4]);
    // An image (view in SHADER_READ_ONLY_OPTIMAL, with a sampler) over the
    // viewport rectangle (x, y, w, h in pixels). One image per Renderer: its
    // descriptor set is written once, because a set a frame in flight still
    // reads must not be rewritten.
    void DrawTextured(VkContext& ctx, VkCommandBuffer cmd, VkImageView view, VkSampler sampler,
                      float x, float y, float w, float h);
    // Viewport and scissor to one rectangle in pixels.
    void SetRect(VkContext& ctx, VkCommandBuffer cmd, float x, float y, float w, float h);

private:
    VkPipeline PipelineFor(VkContext& ctx, bool textured);

    VkShaderModule triVs_ = VK_NULL_HANDLE, triFs_ = VK_NULL_HANDLE;
    VkShaderModule fsVs_ = VK_NULL_HANDLE, texFs_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout texSetLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout triLayout_ = VK_NULL_HANDLE, texLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    VkDescriptorSet texSet_ = VK_NULL_HANDLE;
    VkImageView texSetView_ = VK_NULL_HANDLE;
    VkFormatPipelines tri_, tex_;
};

// ---------------------------------------------------------------- frames
struct Rgba { int r, g, b, a; };

struct Image {
    std::vector<uint8_t> px;
    uint32_t w = 0, h = 0;
    Rgba At(uint32_t x, uint32_t y) const;
};

// Calls VK_BeginFrame until it returns Ok, pumping events between tries.
// DeviceLost or no Ok within maxTries is a Fail.
bool BeginFrame(VkContext& ctx, VkFrame& f, int maxTries = 300);
// VK_EndFrame; anything but Ok is a Fail.
bool EndFrame(VkContext& ctx, const VkFrame& f);
// VK_BeginFrame / VK_EndFrame, each timed with a steady clock. Every call
// through these (and through BeginFrame / EndFrame / TriangleFrame) updates the
// longest single call since ResetFrameTiming.
VkFrameStatus TimedBeginFrame(VkContext& ctx, VkFrame& f);
VkFrameStatus TimedEndFrame(VkContext& ctx, const VkFrame& f);
void   ResetFrameTiming();
double MaxFrameCallMs();

// One frame: clear to blue, a red triangle over the centre, readback. Checks
// the centre is red and a corner is blue. `what` names the frame in a Fail.
bool TriangleFrame(VkContext& ctx, Renderer& r, const char* what);

// Byte expected for a colour channel value c in [0,1] on this context's
// swapchain (sRGB-encoded on an _SRGB format).
int ExpectedByte(const VkContext& ctx, float c);
bool Near(const Rgba& p, int r, int g, int b, int tol);
bool IsSrgb(VkFormat f);

} // namespace smoke
