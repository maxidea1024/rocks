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
// - AlphaBlend: alpha 평면의 마커로 lerp·min·max·더하기(절차 layer).
// - Excluded: 앞 값 그대로이고 Premultiplied 묶음에서도 빠진다. 패치가 바꾸지 않는 칠
//   layer다(15.6절 — UE renderer가 켜지 않은 target layer).
// - Replace: 앞 값을 이 값으로 바꾼다. 스크립트 brush의 결과다(18.5절). 앞 값을 8 bit로 반올림한
//   것이 이 값과 같으면 앞의 16 bit 값을 그대로 둔다: brush는 8 bit를 받으므로, 바꾸지 않은 정점의
//   아래 자리를 잃지 않는다. edit layer alpha를 보지 않고 Premultiplied 묶음에서 빠진다.
enum class TerrainWeightBlendMode : uint8 {
    Additive,
    Subtractive,
    Passthrough,
    AlphaBlend,
    Excluded,
    Replace,
};

} // namespace rocks
