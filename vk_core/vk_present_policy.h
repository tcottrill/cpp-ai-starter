// SPDX-License-Identifier: MIT
// vk_present_policy.h - choice of present mode, separate from surface
// creation so it can be tested without a GPU.
#pragma once

#include <cstdint>

#include "vk_vulkan.h"

// Strict:     what the caller asked for. vsync means FIFO; no vsync means
//             IMMEDIATE, then MAILBOX, then FIFO.
// LowLatency: MAILBOX whenever offered (it replaces a queued image instead of
//             building a FIFO backlog of stale frames), else as Strict.
//             MAILBOX never blocks, so the caller must cap its frame rate.
enum class VkPresentPref { Strict, LowLatency };

inline VkPresentModeKHR VK_ChoosePresentMode(bool vsync, VkPresentPref pref,
                                             const VkPresentModeKHR* modes, uint32_t count)
{
    auto offered = [&](VkPresentModeKHR m) {
        for (uint32_t i = 0; modes && i < count; ++i)
            if (modes[i] == m) return true;
        return false;
    };

    if (pref == VkPresentPref::LowLatency && offered(VK_PRESENT_MODE_MAILBOX_KHR))
        return VK_PRESENT_MODE_MAILBOX_KHR;
    if (vsync)
        return VK_PRESENT_MODE_FIFO_KHR;
    if (offered(VK_PRESENT_MODE_IMMEDIATE_KHR))
        return VK_PRESENT_MODE_IMMEDIATE_KHR;
    if (pref == VkPresentPref::Strict && offered(VK_PRESENT_MODE_MAILBOX_KHR))
        return VK_PRESENT_MODE_MAILBOX_KHR;
    return VK_PRESENT_MODE_FIFO_KHR;   // always available per the spec
}

// True when a program presenting with `mode` must cap its own frame rate:
// MAILBOX and IMMEDIATE never block. False for FIFO and FIFO_RELAXED, which
// pace the loop to the display; running a limiter on top of them stutters.
// Any other mode (the shared-refresh ones) counts as needing a limiter.
inline bool VK_PresentModeNeedsLimiter(VkPresentModeKHR mode)
{
    return mode != VK_PRESENT_MODE_FIFO_KHR && mode != VK_PRESENT_MODE_FIFO_RELAXED_KHR;
}
