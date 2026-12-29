#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RasterCodec/RasterDecode.h>

namespace rocks::raster {

// 그림 안의 사각형이다(화소 단위, 왼쪽 위 기준).
struct RasterRegion {
    uint32 x = 0;
    uint32 y = 0;
    uint32 width = 0;
    uint32 height = 0;
};

// 긴 그림에서 짧은 변을 한 변으로 하는 가운데 정사각형이다. 크기가 0이면 빈 사각형이다.
//   CenteredSquare(1920, 1080);   // {420, 0, 1080, 1080}
constexpr RasterRegion CenteredSquare(uint32 width, uint32 height) noexcept {
    const uint32 side = width < height ? width : height;
    return {.x = (width - side) / 2, .y = (height - side) / 2, .width = side, .height = side};
}

// source의 region을 width × height RGBA8 그림으로 줄인다. 화소마다 덮는 원본 넓이의 평균이다. 색은
// sRGB로 보고 선형 값에서 알파로 무게를 두어 섞는다(투명한 화소의 색이 번지지 않는다). 크기가
// 같으면 그대로 잘라낸다. source와 out은 다른 그림이어야 한다.
//
// 사용 예(화면을 192 × 192 썸네일로):
//   raster::RasterImage small(allocator);
//   const auto square = raster::CenteredSquare(view.width, view.height);
//   if (auto shrunk = raster::ShrinkRgba8(view, square, 192, 192, allocator, small); !shrunk) {
//       return shrunk;
//   }
//
// 오류: source가 RGBA8이 아니거나 화소 수가 크기와 다름, 빈 크기, region이 그림 밖, 키우기(width나
// height가 region보다 큼)는 InvalidArgument, 할당 실패 OutOfMemory. 실패하면 out은 정해지지 않는다.
ROCKS_RASTERCODEC_API Result<void> ShrinkRgba8(const RasterImage& source,
                                               const RasterRegion& region, uint32 width,
                                               uint32 height, Allocator& scratch,
                                               RasterImage& out) noexcept;

} // namespace rocks::raster
