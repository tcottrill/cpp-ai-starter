#pragma once
// ft_vulkan.h - the Vulkan surface check for the environment step. Declares the
// few Vulkan types it needs and dlopens libvulkan.so.1; no Vulkan header.
#include <string>

#include "sys_window.h"

// Creates a Vulkan instance with the extensions the window asks for, makes a
// surface for the window, destroys both, and says what happened in one line.
// Every stage is also logged with the "vulkan" tag. Never throws, never exits.
std::string FtCheckVulkan(ISystemWindow& window);
