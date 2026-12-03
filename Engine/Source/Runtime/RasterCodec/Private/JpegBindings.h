#pragma once

#include <RasterCodec/Detail/ExternalAllocation.h>
#include <rocksjpeg.h>

namespace rocks::raster::detail {

inline const RocksJpegAllocator jpegAllocator = {ExternalAllocate, ExternalFree};

class JpegAllocatorBinding {
public:
    JpegAllocatorBinding() noexcept : previous_(RocksJpegBindAllocator(&jpegAllocator)) {
    }

    ~JpegAllocatorBinding() noexcept {
        RocksJpegBindAllocator(previous_);
    }

    JpegAllocatorBinding(const JpegAllocatorBinding&) = delete;
    JpegAllocatorBinding& operator=(const JpegAllocatorBinding&) = delete;

private:
    const RocksJpegAllocator* previous_;
};

} // namespace rocks::raster::detail
