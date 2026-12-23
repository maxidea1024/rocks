// Copyright 2023 Intel Corporation
// SPDX-License-Identifier: Apache-2.0

#pragma once

#include "common/common.h"

#if defined(_WIN32)
  #define OIDN_MODULE_EXPORT extern "C" __declspec(dllexport)
#else
  #define OIDN_MODULE_EXPORT extern "C" __attribute__ ((visibility ("default")))
#endif

#define OIDN_DECLARE_INIT_MODULE(name) \
  OIDN_MODULE_EXPORT void OIDN_CONCAT(OIDN_NAMESPACE_C, OIDN_CONCAT(_init_module_##name##_v, OIDN_VERSION))()

#if defined(OIDN_STATIC_LIB)
  #define OIDN_DECLARE_INIT_STATIC_MODULE(name) void init_##name()
#else
  #define OIDN_DECLARE_INIT_STATIC_MODULE(name) OIDN_DECLARE_INIT_MODULE(name)
#endif

// Rocks: no module is loaded from a file; the CPU device is registered statically
