#pragma once

#include <Base/Types.h>

namespace rocks {

// 편집 도구·edit layer가 다루는 대상 종류다(Docs/Design/Terrain 5.2절 TN2a 세부 — UE
// ELandscapeToolTargetType, LandscapeEditTypes.h:11–18. UE Invalid는 편집 모드 상태 값이라 두지
// 않는다). edit layer의 능력 질의(SupportsTargetType·SupportsAlphaForTargetType·AlphaRange·
// AlphaForTargetType)가 받는다.
// - Heightmap: 높이.
// - Weightmap: 칠 layer weight(구멍 layer 아님).
// - Visibility: 구멍 layer(UE visibility layer).
//
// 사용 예:
//   const auto range = TerrainEditLayer::AlphaRange(TerrainToolTargetType::Heightmap);
enum class TerrainToolTargetType : uint8 {
    Heightmap,
    Weightmap,
    Visibility
};

} // namespace rocks
