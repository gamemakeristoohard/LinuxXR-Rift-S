// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 LinuxXR-Rift-S contributors
// Tests for the Vulkan layer VK_LAYER_LINUXXR_steamvr with the real Vulkan loader and driver.
//   linuxxr_layer_tests on    layer loaded: devices created like Unity's get timeline semaphores and SteamVR's extensions
//   linuxxr_layer_tests off   layer installed, but LINUXXR_STEAMVR not set: nothing may change
// Exit code 77 = skipped (no Vulkan driver, or a driver without timeline semaphores).

#include <cstring>
#include <string>
#include <vector>

#include "check.h"
#include "core/vk_api.h"
#include "core/vk_layer_query.h"
#include "core/vk_requirements.h"

using namespace lxr;

namespace {

PFN_vkVoidFunction dev(VkDevice d, const char* name) { return vk().vkGetDeviceProcAddr(d, name); }

struct Case {
  const char* name;
  std::vector<const char*> extensions;
  void* pNext;
  VkBool32* flag;     // the application's own timelineSemaphore value, if it passes a struct
  VkBool32 appWants;
};

void runCase(VkPhysicalDevice gpu, const Case& c, bool layerOn) {
  std::printf("[%s]\n", c.name);
  float prio = 1.0f;
  VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  q.queueCount = 1;
  q.pQueuePriorities = &prio;
  VkDeviceCreateInfo ci{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
  ci.pNext = c.pNext;
  ci.queueCreateInfoCount = 1;
  ci.pQueueCreateInfos = &q;
  ci.enabledExtensionCount = static_cast<uint32_t>(c.extensions.size());
  ci.ppEnabledExtensionNames = c.extensions.data();
  if (c.flag) *c.flag = c.appWants;

  VkDevice d = VK_NULL_HANDLE;
  CHECK_EQ(static_cast<int>(vk().vkCreateDevice(gpu, &ci, nullptr, &d)), 0);
  if (!d) return;
  if (c.flag) CHECK_EQ(*c.flag, c.appWants);  // the application's struct is left as it was

  auto query = reinterpret_cast<PFN_lxrEnabledExtensions>(dev(d, kEnabledExtensionsFunction));
  CHECK_EQ(query != nullptr, layerOn);
  if (query) {
    const auto list = splitExtensions(query(d));
    const auto supported = vkAvailableDeviceExtensions(gpu);
    CHECK(containsExtension(list, kTimelineFeatureToken));
    for (const char* e : {"VK_KHR_timeline_semaphore", "VK_KHR_external_memory_fd", "VK_KHR_external_semaphore_fd",
                          "VK_KHR_get_memory_requirements2"})
      CHECK_EQ(containsExtension(list, e), containsExtension(supported, e));  // lavapipe has no semaphore_fd
    for (const char* e : c.extensions) CHECK(containsExtension(list, e));
    // The five functions whose absence crashes SteamVR (SteamVR-for-Linux issue 1049), and the semaphore ones
    for (const char* fn : {"vkGetMemoryFdKHR", "vkGetSemaphoreFdKHR", "vkImportSemaphoreFdKHR",
                           "vkGetImageMemoryRequirements2KHR", "vkGetBufferMemoryRequirements2KHR",
                           "vkWaitSemaphoresKHR", "vkSignalSemaphoreKHR", "vkGetSemaphoreCounterValueKHR"})
      if (!std::strstr(fn, "SemaphoreFd") || containsExtension(supported, "VK_KHR_external_semaphore_fd"))
        CHECK(dev(d, fn) != nullptr);

    // Really use one
    auto create = reinterpret_cast<PFN_vkCreateSemaphore>(dev(d, "vkCreateSemaphore"));
    auto destroy = reinterpret_cast<PFN_vkDestroySemaphore>(dev(d, "vkDestroySemaphore"));
    auto signal = reinterpret_cast<PFN_vkSignalSemaphoreKHR>(dev(d, "vkSignalSemaphoreKHR"));
    auto value = reinterpret_cast<PFN_vkGetSemaphoreCounterValueKHR>(dev(d, "vkGetSemaphoreCounterValueKHR"));
    VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
    type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
    type.initialValue = 3;
    VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    sci.pNext = &type;
    VkSemaphore s = VK_NULL_HANDLE;
    CHECK_EQ(static_cast<int>(create(d, &sci, nullptr, &s)), 0);
    VkSemaphoreSignalInfo si{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO};
    si.semaphore = s;
    si.value = 8;
    CHECK_EQ(static_cast<int>(signal(d, &si)), 0);
    uint64_t v = 0;
    CHECK_EQ(static_cast<int>(value(d, s, &v)), 0);
    CHECK_EQ(v, uint64_t{8});
    destroy(d, s, nullptr);
  }
  CHECK(dev(d, "vkNoSuchFunctionLXR") == nullptr);
  reinterpret_cast<PFN_vkDestroyDevice>(dev(d, "vkDestroyDevice"))(d, nullptr);
}

}  // namespace

int main(int argc, char** argv) {
  const bool layerOn = argc > 1 && std::strcmp(argv[1], "on") == 0;
  if (!loadVulkanLoader()) return 77;

  for (uint32_t api : {VK_API_VERSION_1_1, VK_API_VERSION_1_2}) {
    VkApplicationInfo ai{VK_STRUCTURE_TYPE_APPLICATION_INFO};
    ai.apiVersion = api;
    VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
    ici.pApplicationInfo = &ai;
    // Two instances at once: the layer must keep them apart.
    VkInstance inst = VK_NULL_HANDLE, other = VK_NULL_HANDLE;
    if (vk().vkCreateInstance(&ici, nullptr, &inst) != VK_SUCCESS) return 77;
    CHECK_EQ(static_cast<int>(vk().vkCreateInstance(&ici, nullptr, &other)), 0);
    loadVulkanInstanceFunctions(other);
    vk().vkDestroyInstance(other, nullptr);
    loadVulkanInstanceFunctions(inst);
    auto gpus = vkListPhysicalDevices(inst);
    if (gpus.empty()) return 77;
    VkPhysicalDevice gpu = gpus[0].handle;
    if (!containsExtension(vkAvailableDeviceExtensions(gpu), "VK_KHR_timeline_semaphore")) return 77;
    std::printf("GPU %s, API %s\n", gpus[0].name.c_str(), vkVersionString(api).c_str());

    VkPhysicalDeviceTimelineSemaphoreFeatures t{};
    t.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES;
    VkPhysicalDeviceMultiviewFeatures mv{};  // something unrelated in front, like Unity's own feature structs
    mv.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES;
    mv.multiview = VK_TRUE;
    runCase(gpu, {"plain device", {}, nullptr, nullptr, VK_FALSE}, layerOn);
    runCase(gpu, {"unrelated features and an extension", {"VK_KHR_external_memory_fd"}, &mv, nullptr, VK_FALSE}, layerOn);
    mv.pNext = &t;
    runCase(gpu, {"timeline struct, off", {"VK_KHR_timeline_semaphore"}, &mv, &t.timelineSemaphore, VK_FALSE}, layerOn);
    runCase(gpu, {"timeline struct, on", {"VK_KHR_timeline_semaphore"}, &mv, &t.timelineSemaphore, VK_TRUE}, layerOn);
    if (api >= VK_API_VERSION_1_2) {
      VkPhysicalDeviceVulkan12Features f12{};
      f12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
      runCase(gpu, {"Vulkan 1.2 struct, off", {}, &f12, &f12.timelineSemaphore, VK_FALSE}, layerOn);
    }
    vk().vkDestroyInstance(inst, nullptr);
  }
  return lxr_test::summary("linuxxr_layer_tests");
}
