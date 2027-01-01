// Copyright 2018 Intel Corporation
// SPDX-License-Identifier: Apache-2.0

// Rocks: replaces the array source that scripts/blob_to_cpp.py generates from rtlightmap_dir.tza.

#include "rtlightmap_dir.h"

// #embed is a C23 feature, so this file is C (cStandard in ThirdParty.json).
alignas(64) const unsigned char rtlightmap_dir[1830792] = {
  #embed "rtlightmap_dir.tza"
};
