// Copyright 2018 Intel Corporation
// SPDX-License-Identifier: Apache-2.0

// Rocks: replaces the array source that scripts/blob_to_cpp.py generates from rtlightmap_hdr.tza.

#pragma once

#ifdef __cplusplus

namespace oidn::blobs::weights {

  extern "C" const unsigned char rtlightmap_hdr[1830792];

} // namespace oidn::blobs::weights

#else

extern const unsigned char rtlightmap_hdr[1830792];

#endif
