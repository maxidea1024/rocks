#pragma once

#include <Base/Types.h>

namespace rocks {

// edit layer 하나의 높이 섞기 방식이다(Docs/Design/Terrain 5.1절 2·3 — UE EHeightmapBlendMode,
// LandscapeEditLayersHeightmaps.usf:21–24). layer 종류가 정한다: 표준 layer = Additive, spline
// layer = LegacyAlphaBlend, 절차 alpha 섞기 layer = AlphaBlend.
// - Additive: H ← H + a · Hₗ(a = edit layer 높이 alpha, Hₗ = layer 상대 높이).
// - LegacyAlphaBlend: N = a · Hₗ + β · H(β = 높이 alpha 평면의 alpha). 표지가 올림이고 N > H, 또는
//   내림이고 N < H일 때만 H ← N.
// - AlphaBlend: 높이 alpha 평면의 표지로 lerp(섞기)·min·max·더하기를 고른다(세기 a · α).
enum class TerrainHeightBlendMode : uint8 {
    Additive,
    LegacyAlphaBlend,
    AlphaBlend
};

} // namespace rocks
