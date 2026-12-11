// SPDX-License-Identifier: MIT
// smoke_scenarios_port.h - smoke scenarios kept in their own file so that
// smoke_main.cpp stays a readable size. smoke_main.cpp lists them in its
// scenario table (and so in --list) like its own.
#pragma once

namespace smoke {

// Textures created inside a frame (one with its own upload, one in an upload
// batch) and drawn in that same frame.
void ScenarioUploadMidFrame();
// VK_SwapchainImageCount and VK_SwapchainImage, and a copy from the frame's
// image between VK_EndScreenPass and VK_EndFrame.
void ScenarioSwapchainImageAccessor();

} // namespace smoke
