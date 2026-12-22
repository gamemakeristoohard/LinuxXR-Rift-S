// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 LinuxXR-Rift-S contributors
// Minimal OpenXR runtime for tests: xrCreateInstance takes SLOW_RUNTIME_MS, like a SteamVR that hangs or is slow.
// Writes "created" / "destroyed" to the file SLOW_RUNTIME_LOG. xrGetSystem reports "no headset".
#include <openxr/openxr.h>

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>

// From openxr_loader_negotiation.h, which older distribution packages do not contain.
struct XrNegotiateLoaderInfo;
struct NegotiateRuntimeRequest {
  uint32_t structType, structVersion;
  size_t structSize;
  uint32_t runtimeInterfaceVersion;
  XrVersion runtimeApiVersion;
  PFN_xrGetInstanceProcAddr getInstanceProcAddr;
};

namespace {
void note(const char* what) {
  if (FILE* f = std::fopen(std::getenv("SLOW_RUNTIME_LOG"), "a")) {
    std::fprintf(f, "%s\n", what);
    std::fclose(f);
  }
}
XrResult XRAPI_CALL enumExt(const char*, uint32_t cap, uint32_t* count, XrExtensionProperties* p) {
  *count = 1;
  if (cap) {
    std::strcpy(p[0].extensionName, "XR_KHR_vulkan_enable");
    p[0].extensionVersion = 8;
  }
  return XR_SUCCESS;
}
XrResult XRAPI_CALL createInstance(const XrInstanceCreateInfo* ci, XrInstance* out) {
  usleep(static_cast<useconds_t>(std::atoi(std::getenv("SLOW_RUNTIME_MS"))) * 1000);
  // The caller has moved on by now; its strings must still be valid.
  if (ci->enabledExtensionCount != 1 || std::strcmp(ci->enabledExtensionNames[0], "XR_KHR_vulkan_enable") != 0) {
    note("bad create info");
    return XR_ERROR_VALIDATION_FAILURE;
  }
  note("created");
  *out = reinterpret_cast<XrInstance>(0x1234);
  return XR_SUCCESS;
}
XrResult XRAPI_CALL destroyInstance(XrInstance) {
  note("destroyed");
  return XR_SUCCESS;
}
XrResult XRAPI_CALL getSystem(XrInstance, const XrSystemGetInfo*, XrSystemId*) { return XR_ERROR_FORM_FACTOR_UNAVAILABLE; }
XrResult XRAPI_CALL getProps(XrInstance, XrInstanceProperties* p) {
  std::strcpy(p->runtimeName, "SlowRuntime");
  p->runtimeVersion = 1;
  return XR_SUCCESS;
}
XrResult XRAPI_CALL unused() { return XR_ERROR_FUNCTION_UNSUPPORTED; }
XrResult XRAPI_CALL gipa(XrInstance, const char* name, PFN_xrVoidFunction* fn) {
  auto set = [&](auto f) { *fn = reinterpret_cast<PFN_xrVoidFunction>(f); return XR_SUCCESS; };
  if (!std::strcmp(name, "xrEnumerateInstanceExtensionProperties")) return set(enumExt);
  if (!std::strcmp(name, "xrCreateInstance")) return set(createInstance);
  if (!std::strcmp(name, "xrDestroyInstance")) return set(destroyInstance);
  if (!std::strcmp(name, "xrGetSystem")) return set(getSystem);
  if (!std::strcmp(name, "xrGetInstanceProperties")) return set(getProps);
  return set(unused);
}
}  // namespace

extern "C" __attribute__((visibility("default"))) XrResult XRAPI_CALL
xrNegotiateLoaderRuntimeInterface(const XrNegotiateLoaderInfo*, NegotiateRuntimeRequest* r) {
  r->runtimeInterfaceVersion = 1;
  r->runtimeApiVersion = XR_MAKE_VERSION(1, 0, 0);
  r->getInstanceProcAddr = gipa;
  return XR_SUCCESS;
}
