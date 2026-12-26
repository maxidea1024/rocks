#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// LayerBlend 노드에서 layer 하나를 섞는 방식이다(UE ELandscapeLayerBlendType). 저장 형식이라 값을
// 바꾸지 않는다.
ROCKS_ENUM()
enum class TerrainLayerBlendType : uint8 {
    // layer × weight를 더한다.
    WeightBlend = 0,
    // 다른 layer를 다 섞은 결과 위에 weight만큼 덮는다(배열 순서).
    AlphaBlend = 1,
    // 높이로 weight를 고친 뒤 더하고 weight의 합으로 나눈다(돌 틈에 흙이 차는 경계).
    HeightBlend = 2
};

} // namespace rocks
