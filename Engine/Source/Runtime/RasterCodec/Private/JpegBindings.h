#pragma once

#include <RasterCodec/Detail/ExternalAllocation.h>
#include <rocksjpeg.h>

// libjpeg-turbo(jmemrocks) 할당을 이 스레드의 ExternalAllocationScope로 잇는 묶음이다. 묶음은
// libjpeg 사본의 스레드 전역이고 LibJpegTurbo는 정적 라이브러리라 Modular 구성에서는 이 모듈과
// ImageCodec(TIFF 안 JPEG)이 각자 사본을 링크한다 — 그래서 ImageCodec도 자기 사본에 같은 묶음을
// 따로 건다(ExternalBindings.h — 중복이 아니다).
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
