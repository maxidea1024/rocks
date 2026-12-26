#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>

namespace rocks {

// 비어 있던 칸에 넣을 높이를 이웃에서 이어 받는다(Docs/Design/Terrain 7.9.3절 — UE
// FLandscapeEditDataInterface::GetHeightDataInternal의 빈 component 보간과 FillCornerValues).
//
// 이웃한 변이 있으면 그 변의 높이를 그대로 쓰고, 없으면 양 끝 모서리를 잇는다. 안쪽은 가로로 이은
// 값과 세로로 이은 값을 가까운 변까지의 거리로 섞는다. 그래서 이웃과 겹치는 정점은 이웃과 값이
// 같다.
//
// 모서리 번호는 0 = (작은 x, 작은 y), 1 = (큰 x, 작은 y), 2 = (작은 x, 큰 y), 3 = (큰 x, 큰 y)다.
//
// 사용 예:
//   TerrainMissingHeights missing;
//   missing.left = leftNeighborLastColumn;       // CSQ + 1개, y 순
//   missing.corners[1] = upperRightNeighborCorner;
//   auto filled = missing.Fill(63, heights.View());   // 64 × 64개, 행 우선
//
// 수명: span은 Fill 호출 동안만 읽는다.
struct ROCKS_TERRAINTOOLS_API TerrainMissingHeights {
    static constexpr usize CornerCount = 4;

    // 이웃과 겹치는 줄의 높이다. 왼쪽과 오른쪽은 y 순, 위(작은 y)와 아래(큰 y)는 x 순이고 길이는
    // 모두 component quad 수 + 1이다. 이웃이 없으면 비운다.
    Span<const uint16> left;
    Span<const uint16> right;
    Span<const uint16> top;
    Span<const uint16> bottom;

    // 대각선 이웃과 겹치는 정점의 높이다. 이웃이 없으면 비운다.
    Optional<uint16> corners[CornerCount];

    // 빈 모서리를 이웃 모서리에서 옮겨 채운다(UE FillCornerValues — 순서까지 같다). 모두 비었으면
    // 아무것도 하지 않고 거짓이다.
    static bool SpreadCorners(Optional<uint16> (&corners)[CornerCount]) noexcept;

    // 칸 하나의 높이 (componentSizeQuads + 1)²개를 행 우선으로 out에 쓴다. 오류: 허용 밖 component
    // 크기, 0이나 quad 수 + 1이 아닌 줄 길이, 맞지 않는 out 길이, 이웃이 하나도 없으면
    // InvalidArgument다(out은 그대로다).
    Result<void> Fill(int32 componentSizeQuads, Span<uint16> out) const noexcept;
};

} // namespace rocks
