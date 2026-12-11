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
