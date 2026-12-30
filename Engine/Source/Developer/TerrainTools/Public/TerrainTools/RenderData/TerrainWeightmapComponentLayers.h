#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>

namespace rocks {

// weightmap 배치·텍스처 조립에 넣는 component 하나의 칠 layer들이다(Docs/Design/Terrain 2.4절
// 렌더 데이터 규칙 5·6).
//
// - coordinate: 묶음 격자 좌표 (cx, cy)다(0 – 255 — 묶음 원점에서 센 component 수).
// - layers: 병합 결과 순서의 칠 layer 평면(구멍 layer 포함)이다. 평면마다 component 정점
//   (componentSizeQuads + 1)²개를 행 우선으로 둔 8 bit weight다.
//
// 사용 예:
//   const Span<const uint8> planes[2] = {grass.weights.View(), hole.weights.View()};
//   TerrainWeightmapComponentLayers input;
//   input.coordinate = IntVec2(3, 1);
//   input.layers = Span<const Span<const uint8>>(planes);
//
// 수명: 평면 byte를 빌려 볼 뿐이다. 이 값을 넘긴 함수가 끝날 때까지 평면이 살아 있어야 한다.
struct TerrainWeightmapComponentLayers {
    IntVec2 coordinate;
    Span<const Span<const uint8>> layers;
};

} // namespace rocks
