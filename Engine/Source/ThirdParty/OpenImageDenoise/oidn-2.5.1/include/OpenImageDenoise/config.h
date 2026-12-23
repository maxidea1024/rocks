// Copyright 2018 Intel Corporation
// SPDX-License-Identifier: Apache-2.0

// Rocks: written by hand from config.h.in with the values of this import (static library, CPU device, RTLightmap weights only).

#pragma once

#define OIDN_VERSION_MAJOR 2
#define OIDN_VERSION_MINOR 5
#define OIDN_VERSION_PATCH 1
#define OIDN_VERSION 20501
#define OIDN_VERSION_STRING "2.5.1"
#define OIDN_VERSION_STRING_SHORT "2.5.1"

#define OIDN_STATIC_LIB

#define OIDN_API_NAMESPACE_BEGIN
#define OIDN_API_NAMESPACE_END
#define OIDN_API_NAMESPACE_USING
#if defined(__cplusplus)
  #define OIDN_API_EXTERN_C extern "C"
#else
  #define OIDN_API_EXTERN_C
#endif
#define OIDN_NAMESPACE oidn
#define OIDN_NAMESPACE_C oidn
#define OIDN_NAMESPACE_BEGIN namespace oidn {
#define OIDN_NAMESPACE_END }
#define OIDN_NAMESPACE_USING using namespace OIDN_NAMESPACE;

#define OIDN_API_IMPORT OIDN_API_EXTERN_C
#define OIDN_API_EXPORT OIDN_API_EXTERN_C
#define OIDN_API OIDN_API_IMPORT

#if defined(_WIN32)
  #define OIDN_DEPRECATED(msg) __declspec(deprecated(msg))
#else
  #define OIDN_DEPRECATED(msg) __attribute__((deprecated(msg)))
#endif

#define OIDN_DEVICE_CPU
#define OIDN_FILTER_RTLIGHTMAP
