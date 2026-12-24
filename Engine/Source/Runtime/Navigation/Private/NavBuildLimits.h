#pragma once

// navmesh 빌드 고정 값과 tile 범위 한도다(Docs/Design/Navigation 2.2·5.3절 — 빌드·레벨 데이터
// 쓰기·지문이 같은 값을 쓴다. 지문은 이 값들을 담아 바뀌면 저장 데이터가 저절로 무효가 된다).
#include "NavBoundsTiles.h"
#include "NavBuildPlan.h"

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>

#include <Recast.h>

namespace rocks::navigation {

// 고정 값이다(UE와 같다 — RecastNavMeshGenerator.cpp:5360–5368, 2.2절).
constexpr int NavMaxVertsPerPoly = 6;
constexpr float NavDetailSampleDistance = 600.0f; // cm
constexpr float NavDetailSampleMaxError = 1.0f;   // cm
constexpr float NavMaxEdgeLengthWorld = 1200.0f;  // cm(voxel 수 = trunc(1200 / cellSize))
// tile 가장자리 여유 voxel이다(borderSize = walkableRadius + 3 — upstream RecastDemo·UE).
constexpr int NavBorderPadding = 3;
// tile 수 상한이다(DT_POLYREF64 tile bit 28).
constexpr uint64 NavMaxTiles = uint64{1} << 28;
// tile 자리 여유 배수다(4.10절 NV4a2 — 경계가 넓어져도 전체 다시 짓기를 줄인다).
constexpr uint64 NavTilePoolHeadroom = 2;
// 셀로 나눈 데이터의 navmesh가 처음 잡는 tile 자리 상한이다(8.2절 ND66 — 맵 전체만큼 잡지 않는다).
constexpr uint64 NavStreamingInitialTiles = 16384;
// span 높이 상한(voxel)이다(upstream RC_SPAN_HEIGHT_BITS 13 — 넘는 높이는 rasterize가 잘라 버린다).
constexpr double NavMaxSpanHeight = static_cast<double>(RC_SPAN_MAX_HEIGHT);
// tile 번호 절댓값 상한이다(int tile 번호와 tx + 1이 넘치지 않게).
constexpr double NavMaxTileCoordinate = static_cast<double>(1 << 30);
// 원점에서 tile 범위(가장자리 포함)까지의 거리 상한(cm)이다. Recast는 float라 이 안에서 좌표 간격이
// 0.5 cm 이하다(1.3절 — 2^22 cm, 약 41 km). 떨어진 경계 여럿이면 원점이 그 사이 빈 곳에 놓여
// 경계가 모두 멀 수 있으므로 정밀도가 무너지기 전에 거부한다(UE는 Recast를 double로 쓴다).
constexpr double NavMaxRecastCoordinate = 4194304.0;

// tile 가장자리 폭(cm — borderSize × cs)이다.
inline double TileBorder(const NavBuildPlan& plan) noexcept {
    return static_cast<double>(plan.config.borderSize) * static_cast<double>(plan.config.cs);
}

// tile 번호가 int에 들고 tile 범위(가장자리 border 포함)가 float 정밀도 한도 안인지 본다.
inline bool TileRangeInLimits(const NavBoundsTiles& tiles, double tileWidth,
                              double border) noexcept {
    if (!math::IsFinite(tiles.firstX) || !math::IsFinite(tiles.lastX) ||
        !math::IsFinite(tiles.firstY) || !math::IsFinite(tiles.lastY) ||
        tiles.firstX < -NavMaxTileCoordinate || tiles.lastX > NavMaxTileCoordinate ||
        tiles.firstY < -NavMaxTileCoordinate || tiles.lastY > NavMaxTileCoordinate) {
        return false;
    }

    const double reach = math::Max(math::Max(math::Abs(tiles.firstX * tileWidth - border),
                                             math::Abs((tiles.lastX + 1.0) * tileWidth + border)),
                                   math::Max(math::Abs(tiles.firstY * tileWidth - border),
                                             math::Abs((tiles.lastY + 1.0) * tileWidth + border)));
    return reach <= NavMaxRecastCoordinate;
}

} // namespace rocks::navigation
