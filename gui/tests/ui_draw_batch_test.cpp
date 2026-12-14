// SPDX-License-Identifier: MIT
#include "ui_draw_batch.h"
#include "ui_draw_gpu_stats.h"
#include <cstdio>

static int failures = 0;
static void Check(bool ok, const char* name) { std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name); if (!ok) ++failures; }
int main() {
    UIDrawSpriteRectCommand a{}, b{};
    a.texture = b.texture = 1;
    Check(UIDrawSpriteCompatible(a, b), "same texture and uniforms merge");
    b.tint.x = 0.5f;
    Check(!UIDrawSpriteCompatible(a, b), "tint changes split batches");
    b = a; b.brightness = 0.5f;
    Check(!UIDrawSpriteCompatible(a, b), "brightness changes split batches");
    b = a; b.texture = 2;
    Check(!UIDrawSpriteCompatible(a, b), "texture changes split batches");
    b = a; b.rotation = UIDrawRotation::CW90;
    Check(UIDrawSpriteCompatible(a, b), "UV rotation stays per vertex");
    Check(UIDrawTextBatchContinues((void*)1, (void*)1, UIDrawCommandType::Text), "same font continues");
    Check(!UIDrawTextBatchContinues((void*)1, (void*)2, UIDrawCommandType::Text), "different font splits");
    Check(!UIDrawTextBatchContinues((void*)1, (void*)1, UIDrawCommandType::ClipPush), "clip splits text");
    Check(!UIDrawTextBatchContinues((void*)1, (void*)1, UIDrawCommandType::Rect), "primitive splits text");
    UIDrawList list;
    auto sprite = [&]() { list.AddSpriteRect(Rect2D(0, 0, 10, 10), a.texture, a.uv); };
    sprite(); sprite();
    list.AddRect(Rect2D(0, 0, 10, 10), Vec4(1, 0, 0, 0.5f));
    sprite();
    list.PushClip(0, 0, 5, 5); sprite(); sprite(); list.PopClip(); sprite();
    UIDrawOrder order; order.Build(list);
    Check(UIDrawSpriteBatchCount(list, order, 0) == 2, "adjacent sprites stop before overlapping primitive");
    Check(UIDrawSpriteBatchCount(list, order, 3) == 1, "clip push stops sprite batch");
    Check(UIDrawSpriteBatchCount(list, order, 5) == 2, "sprites merge inside same clip");
    Check(UIDrawSpriteBatchCount(list, order, 8) == 1, "clip pop preserves painter boundary");
    auto& cmds = list.CommandsMutable();
    cmds[1].spriteRect.brightness = 0.5f;
    Check(UIDrawSpriteBatchCount(list, order, 0) == 1, "actual sorted walk respects uniform changes");
    UIDrawList sorted;
    sorted.AddSpriteRect(Rect2D(0, 0, 10, 10), a.texture, a.uv, a.tint, 1, UIDrawLayer::Content, 2);
    sorted.AddSpriteRect(Rect2D(0, 0, 10, 10), UITextureId(2), a.uv, a.tint, 1, UIDrawLayer::Content, 0);
    sorted.AddSpriteRect(Rect2D(0, 0, 10, 10), a.texture, a.uv, a.tint, 1, UIDrawLayer::Content, 1);
    order.Build(sorted);
    Check(order.Reordered() && UIDrawSpriteBatchCount(sorted, order, 0) == 1 &&
        UIDrawSpriteBatchCount(sorted, order, 1) == 2, "batch walk follows sorted painter order");
    UIDrawGPUStats::BeginFrame();
    { UIDrawGPUStats::RenderScope outer; UIDrawGPUStats::Draw(); UIDrawGPUStats::Draw(); }
    Check(UIDrawGPUStats::LastRender() == 2 && UIDrawGPUStats::FrameDraws() == 2, "actual draws counted per Render");
    { UIDrawGPUStats::RenderScope second; UIDrawGPUStats::Draw(); }
    Check(UIDrawGPUStats::LastRender() == 1 && UIDrawGPUStats::FrameDraws() == 3, "multiple Render calls accumulate frame total");
    UIDrawGPUStats::Draw();
    Check(UIDrawGPUStats::FrameDraws() == 3, "font draws outside UI are excluded");
    UIDrawGPUStats::BeginFrame();
    Check(UIDrawGPUStats::FrameDraws() == 0, "frame count resets");
    std::printf("%d batching failures\n", failures);
    return failures ? 1 : 0;
}
