#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Graphics/DeviceCaps.h>

namespace rocks::render {

// 격자 텍스처의 한 변이 되도록 넘지 않는 크기다(texel). 타일 하나가 이보다 크면 타일 하나씩
// 그린다.
inline constexpr int32 RuntimeVirtualTexturePageGridSide = 2048;

// 페이지 여럿을 한 번에 그리는 중간 텍스처의 칸 나누기다(Docs/Design/VirtualTexture 6.5절). 칸
// 하나가 테두리를 포함한 타일 하나다. 칸 수는 축마다 2의 거듭제곱이다. 프레임마다 다른 타일 수에도
// 텍스처의 크기가 몇 가지로 모여 그래프의 풀이 다시 쓴다.
//
// 사용 예:
//   const uint32 capacity = RuntimeVirtualTexturePageGrid::Capacity(limits, paddedTileSize);
//   for (usize first = 0; first < pages.Size(); first += capacity) {
//       const auto chunk = pages.Slice(first, math::Min<usize>(capacity, pages.Size() - first));
//       const auto grid = RuntimeVirtualTexturePageGrid::Make(
//           limits, paddedTileSize, static_cast<uint32>(chunk.Size()));
//       const IntVec2 origin = grid.Origin(0);   // 첫 페이지의 왼쪽 위 texel
//   }
struct ROCKS_RENDERER_API RuntimeVirtualTexturePageGrid {
    // 격자 하나에 들어가는 타일의 최대 수다. 타일이 장치의 텍스처보다 크면 0이다.
    static uint32 Capacity(const graphics::DeviceLimits& limits, uint32 paddedTileSize) noexcept;

    // pages개를 담는 가장 작은 격자다. pages가 0이거나 Capacity보다 크면 빈 격자다.
    static RuntimeVirtualTexturePageGrid Make(const graphics::DeviceLimits& limits,
                                              uint32 paddedTileSize, uint32 pages) noexcept;

    bool IsEmpty() const noexcept {
        return cells.x <= 0;
    }

    // 텍스처의 크기다(texel).
    IntVec2 Size() const noexcept {
        return IntVec2(cells.x * cellSize, cells.y * cellSize);
    }

    // page번째 페이지의 왼쪽 위 texel이다.
    IntVec2 Origin(uint32 page) const noexcept {
        const int32 index = static_cast<int32>(page);
        return IntVec2(index % cells.x * cellSize, index / cells.x * cellSize);
    }

    // 앞에서부터 pages개가 쓰는 범위다. 나머지는 압축하지 않는다.
    IntVec2 UsedSize(uint32 pages) const noexcept;

    IntVec2 cells{0, 0};
    int32 cellSize = 0;
};

} // namespace rocks::render
