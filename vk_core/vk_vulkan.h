// SPDX-License-Identifier: MIT
// The one place the module includes the Vulkan header. Prototypes are off:
// every call goes through a function pointer the module loads itself, so a
// global vkXxx name is never linked. Works with only vk_core\ on the include
// path.
#pragma once

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif

#include "third_party/vulkan/vulkan.h"
