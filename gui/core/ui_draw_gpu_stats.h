// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>

// Main-thread counters at API draw sites, scoped to the renderers' Render.
// Font uploads that fail before an API draw are never counted.
namespace UIDrawGPUStats {
struct State { uint64_t frame = 0, last = 0, current = 0; bool recording = false; };
inline State& Get() { static State state; return state; }
inline bool& BatchingEnabled() { static bool enabled = true; return enabled; }
using ReportCallback = void (*)(uint64_t);
inline ReportCallback& Report() { static ReportCallback callback = nullptr; return callback; }
inline void BeginFrame() { Get().frame = 0; }
inline void Draw() { auto& s = Get(); if (s.recording) { ++s.current; ++s.frame; } }
inline uint64_t LastRender() { return Get().last; }
inline uint64_t FrameDraws() { return Get().frame; }
struct RenderScope {
    RenderScope() { Get().current = 0; Get().recording = true; }
    ~RenderScope() {
        Get().last = Get().current;
        Get().recording = false;
        if (Report()) Report()(Get().last);
    }
};
}
