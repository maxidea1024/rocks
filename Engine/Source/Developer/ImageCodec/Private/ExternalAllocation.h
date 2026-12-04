#pragma once

#include <RasterCodec/Detail/ExternalAllocation.h>

namespace rocks::image::detail {

using raster::detail::ExternalAllocate;
using raster::detail::ExternalAllocateZeroed;
using raster::detail::ExternalAllocationScope;
using raster::detail::ExternalFree;
using raster::detail::ExternalReallocate;

} // namespace rocks::image::detail
