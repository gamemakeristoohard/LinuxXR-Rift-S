// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 LinuxXR-Rift-S contributors
// SteamVR path of XrContext with a runtime that answers slowly: the caller (Unity's main thread) must never be blocked
// longer than the limit, and an instance that arrives too late must be destroyed again.
//   test_slow_steamvr <manifest in a folder called SteamVR> <log file>
#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "check.h"
#include "core/xr_context.h"

using namespace lxr;

static std::string slurp(const std::string& p) {
  std::ifstream f(p);
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}

int main(int, char** argv) {
  const std::string manifest = argv[1], log = argv[2];
  unlink(log.c_str());
  setenv("SLOW_RUNTIME_LOG", log.c_str(), 1);
  setenv("LINUXXR_ASSUME_STEAMVR_RUNNING", "1", 1);
  if (!loadOpenXRLoader()) return 77;
  XrContextConfig cfg;
  cfg.runtimePreference = manifest;
  cfg.steamVRTimeoutMs = 400;
  auto timed = [&](XrContext& c) {
    auto t = std::chrono::steady_clock::now();
    CHECK(!c.createInstance(cfg));
    CHECK(c.unavailable());
    CHECK(c.runtime().kind == RuntimeKind::SteamVR);
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
  };

  // 1. Too slow: give up after the limit; a second Play meanwhile returns at once
  setenv("SLOW_RUNTIME_MS", "1200", 1);
  {
    XrContext c;
    double t = timed(c);
    CHECK(t >= 0.35 && t < 0.9);
    CHECK_EQ(slurp(log), std::string(""));
    XrContext again;
    CHECK(timed(again) < 0.1);
  }
  usleep(1300 * 1000);
  CHECK_EQ(slurp(log), std::string("created\ndestroyed\n"));  // cleaned up although nobody waited

  // 2. In time: exactly one instance, "no headset" is reported, instance released
  setenv("SLOW_RUNTIME_MS", "100", 1);
  unlink(log.c_str());
  {
    XrContext c;
    CHECK(timed(c) < 0.39);
  }
  CHECK_EQ(slurp(log), std::string("created\ndestroyed\n"));
  return lxr_test::summary("linuxxr_slow_steamvr");
}
