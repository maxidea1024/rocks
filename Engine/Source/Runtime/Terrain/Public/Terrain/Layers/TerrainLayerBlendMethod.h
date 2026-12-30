#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 칠 layer들 사이의 섞기 방식이다(Docs/Design/Terrain 2.6절·5.1절 4 — UE
// ELandscapeTargetLayerBlendMethod, LandscapeEditTypes.h:32–38). 칠 layer 정의(TerrainLayerInfo)의
// 필드이고 병합(TerrainMerge)이 읽는다.
// - None: 다른 칠 layer와 섞지 않는다(weight를 그대로 둔다). 새 layer info의 기본이다.
// - FinalWeightBlending: 모든 edit layer를 섞은 뒤 이 방식 layer끼리 weight 합이 1이 되게 나눈다.
// - PremultipliedAlphaBlending: edit layer마다 같은 blendGroup 안에서 앞 결과를 그 edit layer
//   weight 합만큼 덜어 내고 섞는다.
ROCKS_ENUM()
enum class TerrainLayerBlendMethod : uint8 {
    None,
    FinalWeightBlending,
    PremultipliedAlphaBlending
};

} // namespace rocks
