#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>

namespace rocks {

// 높이 질의(TerrainHeightQuery)가 빌리는 component 하나다(Docs/Design/Terrain 4.4절 TN1f 세부).
//
// - sectionBase: 지형 정점 좌표(UE SectionBase). componentSizeQuads의 배수다.
// - heights: (CSQ + 1)² 정점의 16 bit 높이(행 우선, 2.1절 부호 — TerrainHeightCodec). 에디터는 병합
//   높이, 게임은 쿠킹 충돌 높이를 넘긴다.
// - holes: CSQ² 칸(행 우선)의 구멍 표지. 0이 아니면 구멍이다. 비면 구멍이 없다.
//
// 사용 예:
//   TerrainHeightQueryComponent component{IntVec2(0, 0), merged.heights.View(), {}};
//
// 수명: 배열은 TerrainHeightQuery가 사는 동안 빌린다(복사하지 않는다).
struct TerrainHeightQueryComponent {
    IntVec2 sectionBase;
    Span<const uint16> heights;
    Span<const uint8> holes;
};

} // namespace rocks
