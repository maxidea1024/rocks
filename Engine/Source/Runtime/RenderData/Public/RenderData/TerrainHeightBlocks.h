#pragma once

#include <Base/Types.h>

// 지형 component 높이 묶음의 배치다(Docs/Design/Renderer 45.2.12절 TNR1d3). component를 한 변
// TerrainHeightBlockQuads 칸 묶음으로 나누고 묶음마다 local 높이의 최소·최대를 둔다.
//
// 묶음 (x, y)는 칸 [8x, min(8x + 8, Q)) × [8y, min(8y + 8, Q))이고 가장자리 정점을 양쪽 묶음이
// 모두 센다(Q = componentSizeQuads). 배열 자리는 y · 한 변 묶음 수 + x다.
//
// 사용 예:
//   const uint32 side = render::TerrainHeightBlocksPerSide(desc.componentSizeQuads);
//   const Vec2 range = desc.heightBlocks[y * side + x];   // x = 최소, y = 최대
namespace rocks::render {

// 묶음 한 변의 칸 수다.
inline constexpr uint32 TerrainHeightBlockQuads = 8;

// component 한 변의 묶음 수다(끝 묶음은 8칸보다 작을 수 있다).
constexpr uint32 TerrainHeightBlocksPerSide(uint32 componentSizeQuads) noexcept {
    return (componentSizeQuads + TerrainHeightBlockQuads - 1) / TerrainHeightBlockQuads;
}

// component 하나의 묶음 수다.
constexpr usize TerrainHeightBlockCount(uint32 componentSizeQuads) noexcept {
    const usize side = TerrainHeightBlocksPerSide(componentSizeQuads);
    return side * side;
}

} // namespace rocks::render
