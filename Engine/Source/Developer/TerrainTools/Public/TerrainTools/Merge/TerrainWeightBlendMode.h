#pragma once

#include <Base/Types.h>

namespace rocks {

// edit layer 하나가 칠 layer 하나의 weight를 앞 layer들의 병합 값과 섞는
// 방식이다(Docs/Design/Terrain 5.3절 3 — UE EWeightmapBlendMode,
// LandscapeEditLayersWeightmaps.usf:20–23).
//
// - Additive: W + w · alpha(표준 layer 기본).
// - Subtractive: W − w · alpha(edit layer의 subtractiveLayers에 든 칠 layer).
// - Passthrough: 앞 값 그대로(이 edit layer가 그 칠 layer를 다루지 않음 — 절차 layer).
//   UE의 "켰지만 blend params 없음"과 같아서 Premultiplied 묶음의 합에는 그대로 든다.
//   renderer가 켜지 않아 묶음에서 빠지는 UE 경우는 절차 layer 단계(TN15)가 더한다(5.3절 3).
// - AlphaBlend: alpha 평면의 표지로 lerp·min·max·더하기(절차 layer).
enum class TerrainWeightBlendMode : uint8 {
    Additive,
    Subtractive,
    Passthrough,
    AlphaBlend,
};

} // namespace rocks
