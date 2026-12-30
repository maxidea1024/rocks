#pragma once

#include <Base/Types.h>

namespace rocks {

// 구멍 layer weight가 이 값보다 크면 그 정점은 구멍이다(Docs/Design/Terrain 4.2절 — UE
// UpdateDominantLayerBuffer, L/Private/LandscapeEdit.cpp:1883–1889의 255 × 2/3). 구멍 layer는 다른
// 칠 layer와 weight를 겨루지 않는다. 칸의 구멍은 그 칸 왼쪽 위 정점으로 정한다(World 질의 2.7절
// TN2c2b·충돌 TN3).
//
// 사용 예:
//   const bool hole = holeWeights[vertex] > TerrainHoleWeightThreshold;
inline constexpr uint8 TerrainHoleWeightThreshold = 170;

} // namespace rocks
