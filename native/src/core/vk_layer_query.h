// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 LinuxXR-Rift-S contributors
#pragma once
// Contract between libLinuxXR.so and the Vulkan layer VK_LAYER_LINUXXR_steamvr (src/layer/steamvr_layer.cpp).
// Vulkan cannot tell which extensions/features a device was created with, so the layer answers that question.

#include <vulkan/vulkan.h>

namespace lxr {

// Device function answered only by the layer: space separated list of the enabled device extensions, plus
// kTimelineFeatureToken if the timelineSemaphore feature is on.
inline constexpr const char* kEnabledExtensionsFunction = "vkLinuxXREnabledExtensionsLXR";
using PFN_lxrEnabledExtensions = const char*(VKAPI_PTR*)(VkDevice);

inline constexpr const char* kTimelineFeatureToken = "timelineSemaphore";

// Environment variable that loads the layer (enable_environment in its manifest).
inline constexpr const char* kSteamVRLayerEnv = "LINUXXR_STEAMVR";

}  // namespace lxr
