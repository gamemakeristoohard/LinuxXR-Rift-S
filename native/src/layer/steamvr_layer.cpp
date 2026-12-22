// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 LinuxXR-Rift-S contributors
//
// VK_LAYER_LINUXXR_steamvr - small implicit Vulkan layer for the Unity Editor.
//
// SteamVR's OpenXR runtime uses Vulkan timeline semaphores and the fd-based external memory/semaphore extensions on
// the VkDevice it is given, and it crashes the application if they are not enabled. Unity creates its Editor device
// without timeline semaphores, long before any project plug-in is loaded, so a plug-in cannot change that. This layer
// adds the missing extensions and the timelineSemaphore feature in vkCreateDevice - only if the GPU supports them -
// and passes everything else through untouched.
//
// It is only loaded into processes started with LINUXXR_STEAMVR=1 (enable_environment in the layer manifest).
//
// libLinuxXR.so asks the layer what was really enabled through a private device function,
//   const char* vkLinuxXREnabledExtensionsLXR(VkDevice)
// resolved with vkGetDeviceProcAddr (see core/vk_layer_query.h). Without the layer the name resolves to nullptr.

#include <vulkan/vk_layer.h>
#include <vulkan/vulkan.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "core/vk_layer_query.h"

#define LXR_LAYER_EXPORT extern "C" __attribute__((visibility("default")))

namespace {

struct InstanceData {
  VkInstance instance = VK_NULL_HANDLE;
  PFN_vkGetInstanceProcAddr gipa = nullptr;
  PFN_vkDestroyInstance destroyInstance = nullptr;
  PFN_vkEnumerateDeviceExtensionProperties enumerateDeviceExtensions = nullptr;
  PFN_vkGetPhysicalDeviceFeatures2 getFeatures2 = nullptr;
};

struct DeviceData {
  PFN_vkGetDeviceProcAddr gdpa = nullptr;
  PFN_vkDestroyDevice destroyDevice = nullptr;
  std::string enabled;  // space separated; includes lxr::kTimelineFeatureToken when the feature is on
};

std::mutex g_mutex;
std::map<void*, std::shared_ptr<InstanceData>> g_instances;
std::map<void*, std::shared_ptr<DeviceData>> g_devices;

// The first word of every dispatchable handle is the loader's dispatch pointer; a VkPhysicalDevice shares it with its
// VkInstance.
template <typename Handle>
void* keyOf(Handle h) {
  return *reinterpret_cast<void**>(h);
}

std::shared_ptr<InstanceData> instanceData(void* key) {
  std::lock_guard<std::mutex> l(g_mutex);
  auto it = g_instances.find(key);
  return it == g_instances.end() ? nullptr : it->second;
}

std::shared_ptr<DeviceData> deviceData(void* key) {
  std::lock_guard<std::mutex> l(g_mutex);
  auto it = g_devices.find(key);
  return it == g_devices.end() ? nullptr : it->second;
}

bool verbose() {
  static const bool v = std::getenv("LINUXXR_LAYER_DEBUG") != nullptr;
  return v;
}

bool contains(const std::vector<const char*>& list, const char* name) {
  for (auto* e : list)
    if (std::strcmp(e, name) == 0) return true;
  return false;
}

// What SteamVR uses on the application's device. Order: dependencies first.
constexpr const char* kWantedExtensions[] = {
    "VK_KHR_external_memory",      "VK_KHR_external_memory_fd", "VK_KHR_external_semaphore",
    "VK_KHR_external_semaphore_fd", "VK_KHR_external_fence",     "VK_KHR_external_fence_fd",
    "VK_KHR_get_memory_requirements2", "VK_KHR_dedicated_allocation", "VK_KHR_image_format_list",
};
constexpr const char* kTimelineExtension = "VK_KHR_timeline_semaphore";

VKAPI_ATTR VkResult VKAPI_CALL lxrCreateInstance(const VkInstanceCreateInfo* info, const VkAllocationCallbacks* alloc,
                                                 VkInstance* out) {
  auto* link = reinterpret_cast<VkLayerInstanceCreateInfo*>(const_cast<void*>(info->pNext));
  while (link && !(link->sType == VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO && link->function == VK_LAYER_LINK_INFO))
    link = reinterpret_cast<VkLayerInstanceCreateInfo*>(const_cast<void*>(link->pNext));
  if (!link || !link->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;

  PFN_vkGetInstanceProcAddr gipa = link->u.pLayerInfo->pfnNextGetInstanceProcAddr;
  link->u.pLayerInfo = link->u.pLayerInfo->pNext;
  auto create = reinterpret_cast<PFN_vkCreateInstance>(gipa(VK_NULL_HANDLE, "vkCreateInstance"));
  if (!create) return VK_ERROR_INITIALIZATION_FAILED;
  VkResult r = create(info, alloc, out);
  if (r != VK_SUCCESS) return r;

  auto d = std::make_shared<InstanceData>();
  d->instance = *out;
  d->gipa = gipa;
  d->destroyInstance = reinterpret_cast<PFN_vkDestroyInstance>(gipa(*out, "vkDestroyInstance"));
  d->enumerateDeviceExtensions =
      reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(gipa(*out, "vkEnumerateDeviceExtensionProperties"));
  d->getFeatures2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(gipa(*out, "vkGetPhysicalDeviceFeatures2"));
  if (!d->getFeatures2)
    d->getFeatures2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(gipa(*out, "vkGetPhysicalDeviceFeatures2KHR"));
  std::lock_guard<std::mutex> l(g_mutex);
  g_instances[keyOf(*out)] = d;
  return r;
}

VKAPI_ATTR void VKAPI_CALL lxrDestroyInstance(VkInstance instance, const VkAllocationCallbacks* alloc) {
  if (!instance) return;
  std::shared_ptr<InstanceData> d;
  {
    std::lock_guard<std::mutex> l(g_mutex);
    auto it = g_instances.find(keyOf(instance));
    if (it == g_instances.end()) return;
    d = it->second;
    g_instances.erase(it);
  }
  if (d->destroyInstance) d->destroyInstance(instance, alloc);
}

VKAPI_ATTR VkResult VKAPI_CALL lxrCreateDevice(VkPhysicalDevice gpu, const VkDeviceCreateInfo* info,
                                               const VkAllocationCallbacks* alloc, VkDevice* out) {
  auto inst = instanceData(keyOf(gpu));
  auto* link = reinterpret_cast<VkLayerDeviceCreateInfo*>(const_cast<void*>(info->pNext));
  while (link && !(link->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO && link->function == VK_LAYER_LINK_INFO))
    link = reinterpret_cast<VkLayerDeviceCreateInfo*>(const_cast<void*>(link->pNext));
  if (!inst || !link || !link->u.pLayerInfo) return VK_ERROR_INITIALIZATION_FAILED;

  VkLayerDeviceLink* const myLink = link->u.pLayerInfo;
  PFN_vkGetInstanceProcAddr gipa = myLink->pfnNextGetInstanceProcAddr;
  PFN_vkGetDeviceProcAddr gdpa = myLink->pfnNextGetDeviceProcAddr;
  auto create = reinterpret_cast<PFN_vkCreateDevice>(gipa(inst->instance, "vkCreateDevice"));
  if (!create) return VK_ERROR_INITIALIZATION_FAILED;

  // What can this GPU do?
  std::vector<VkExtensionProperties> props;
  if (inst->enumerateDeviceExtensions) {
    uint32_t n = 0;
    inst->enumerateDeviceExtensions(gpu, nullptr, &n, nullptr);
    props.resize(n);
    if (n && inst->enumerateDeviceExtensions(gpu, nullptr, &n, props.data()) < 0) n = 0;
    props.resize(n);
  }
  auto supported = [&](const char* name) {
    for (auto& p : props)
      if (std::strcmp(p.extensionName, name) == 0) return true;
    return false;
  };
  VkPhysicalDeviceTimelineSemaphoreFeatures canTimeline{};
  canTimeline.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES;
  if (inst->getFeatures2 && supported(kTimelineExtension)) {
    VkPhysicalDeviceFeatures2 f2{};
    f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    f2.pNext = &canTimeline;
    inst->getFeatures2(gpu, &f2);
  }
  const bool wantTimeline = canTimeline.timelineSemaphore == VK_TRUE;

  // Extensions: the application's list plus what is missing.
  std::vector<const char*> exts(info->ppEnabledExtensionNames,
                                info->ppEnabledExtensionNames + info->enabledExtensionCount);
  std::string added;
  auto add = [&](const char* name) {
    if (contains(exts, name) || !supported(name)) return;
    exts.push_back(name);
    added += (added.empty() ? "" : " ") + std::string(name);
  };
  for (auto* e : kWantedExtensions) add(e);
  if (wantTimeline) add(kTimelineExtension);

  // Feature: switch it on where the application already lists it (a second struct for the same feature would be
  // invalid), otherwise add a struct. The application's memory is restored after the call.
  VkBool32* appFlag = nullptr;
  for (auto* s = reinterpret_cast<VkBaseOutStructure*>(const_cast<void*>(info->pNext)); s; s = s->pNext) {
    if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES)
      appFlag = &reinterpret_cast<VkPhysicalDeviceTimelineSemaphoreFeatures*>(s)->timelineSemaphore;
    else if (s->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES)
      appFlag = &reinterpret_cast<VkPhysicalDeviceVulkan12Features*>(s)->timelineSemaphore;
  }
  const VkBool32 appValue = appFlag ? *appFlag : VK_FALSE;

  VkDeviceCreateInfo patched = *info;
  patched.enabledExtensionCount = static_cast<uint32_t>(exts.size());
  patched.ppEnabledExtensionNames = exts.data();
  VkPhysicalDeviceTimelineSemaphoreFeatures timeline{};
  timeline.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES;
  timeline.timelineSemaphore = VK_TRUE;
  if (wantTimeline) {
    if (appFlag) {
      *appFlag = VK_TRUE;
    } else {
      timeline.pNext = const_cast<void*>(info->pNext);
      patched.pNext = &timeline;
    }
  }

  link->u.pLayerInfo = myLink->pNext;
  VkResult r = create(gpu, &patched, alloc, out);
  if (appFlag) *appFlag = appValue;
  bool timelineOn = wantTimeline || appValue == VK_TRUE;
  if (r != VK_SUCCESS) {
    // Never keep the Editor from starting: fall back to exactly what the application asked for.
    std::fprintf(stderr, "[LinuxXR layer] vkCreateDevice with SteamVR's extensions failed (%d) - using Unity's own list\n", r);
    link->u.pLayerInfo = myLink->pNext;
    r = create(gpu, info, alloc, out);
    if (r != VK_SUCCESS) return r;
    exts.assign(info->ppEnabledExtensionNames, info->ppEnabledExtensionNames + info->enabledExtensionCount);
    timelineOn = appValue == VK_TRUE;
    added.clear();
  }

  auto d = std::make_shared<DeviceData>();
  d->gdpa = gdpa;
  d->destroyDevice = reinterpret_cast<PFN_vkDestroyDevice>(gdpa(*out, "vkDestroyDevice"));
  for (auto* e : exts) d->enabled += std::string(e) + " ";
  if (timelineOn) d->enabled += lxr::kTimelineFeatureToken;
  if (verbose())
    std::fprintf(stderr, "[LinuxXR layer] device created, timeline semaphores %s, added: %s\n",
                 timelineOn ? "on" : "OFF", added.empty() ? "nothing" : added.c_str());
  std::lock_guard<std::mutex> l(g_mutex);
  g_devices[keyOf(*out)] = d;
  return r;
}

VKAPI_ATTR void VKAPI_CALL lxrDestroyDevice(VkDevice device, const VkAllocationCallbacks* alloc) {
  if (!device) return;
  std::shared_ptr<DeviceData> d;
  {
    std::lock_guard<std::mutex> l(g_mutex);
    auto it = g_devices.find(keyOf(device));
    if (it == g_devices.end()) return;
    d = it->second;
    g_devices.erase(it);
  }
  if (d->destroyDevice) d->destroyDevice(device, alloc);
}

VKAPI_ATTR const char* VKAPI_CALL lxrEnabledExtensions(VkDevice device) {
  auto d = device ? deviceData(keyOf(device)) : nullptr;
  return d ? d->enabled.c_str() : nullptr;  // valid until vkDestroyDevice
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL lxrGetDeviceProcAddr(VkDevice device, const char* name) {
  if (!device || !name) return nullptr;
  if (std::strcmp(name, "vkGetDeviceProcAddr") == 0) return reinterpret_cast<PFN_vkVoidFunction>(lxrGetDeviceProcAddr);
  if (std::strcmp(name, "vkDestroyDevice") == 0) return reinterpret_cast<PFN_vkVoidFunction>(lxrDestroyDevice);
  if (std::strcmp(name, lxr::kEnabledExtensionsFunction) == 0)
    return reinterpret_cast<PFN_vkVoidFunction>(lxrEnabledExtensions);
  auto d = deviceData(keyOf(device));
  return d && d->gdpa ? d->gdpa(device, name) : nullptr;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL lxrGetInstanceProcAddr(VkInstance instance, const char* name) {
  if (!name) return nullptr;
  if (std::strcmp(name, "vkGetInstanceProcAddr") == 0)
    return reinterpret_cast<PFN_vkVoidFunction>(lxrGetInstanceProcAddr);
  if (std::strcmp(name, "vkCreateInstance") == 0) return reinterpret_cast<PFN_vkVoidFunction>(lxrCreateInstance);
  if (std::strcmp(name, "vkDestroyInstance") == 0) return reinterpret_cast<PFN_vkVoidFunction>(lxrDestroyInstance);
  if (std::strcmp(name, "vkCreateDevice") == 0) return reinterpret_cast<PFN_vkVoidFunction>(lxrCreateDevice);
  if (std::strcmp(name, "vkGetDeviceProcAddr") == 0) return reinterpret_cast<PFN_vkVoidFunction>(lxrGetDeviceProcAddr);
  if (std::strcmp(name, "vkDestroyDevice") == 0) return reinterpret_cast<PFN_vkVoidFunction>(lxrDestroyDevice);
  if (!instance) return nullptr;
  auto d = instanceData(keyOf(instance));
  return d && d->gipa ? d->gipa(instance, name) : nullptr;
}

}  // namespace

LXR_LAYER_EXPORT VKAPI_ATTR VkResult VKAPI_CALL
vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface* v) {
  if (!v || v->sType != LAYER_NEGOTIATE_INTERFACE_STRUCT || v->loaderLayerInterfaceVersion < 2)
    return VK_ERROR_INITIALIZATION_FAILED;
  v->loaderLayerInterfaceVersion = 2;
  v->pfnGetInstanceProcAddr = lxrGetInstanceProcAddr;
  v->pfnGetDeviceProcAddr = lxrGetDeviceProcAddr;
  v->pfnGetPhysicalDeviceProcAddr = nullptr;
  return VK_SUCCESS;
}
