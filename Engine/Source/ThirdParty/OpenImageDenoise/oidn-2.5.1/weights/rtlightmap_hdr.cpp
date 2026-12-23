// Copyright 2018 Intel Corporation
// SPDX-License-Identifier: Apache-2.0

// Rocks: replaces the array source that scripts/blob_to_cpp.py generates from rtlightmap_hdr.tza.

#include "rtlightmap_hdr.h"

namespace oidn::blobs::weights {

  // #embed is in C++26. clang supports it in C++23 as an extension.
  #pragma clang diagnostic push
  #pragma clang diagnostic ignored "-Wc23-extensions"
  alignas(64) extern const unsigned char rtlightmap_hdr[1830792] = {
    #embed "rtlightmap_hdr.tza"
  };
  #pragma clang diagnostic pop

} // namespace oidn::blobs::weights
