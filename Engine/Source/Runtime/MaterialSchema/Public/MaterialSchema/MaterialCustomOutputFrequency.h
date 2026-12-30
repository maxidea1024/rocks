#pragma once

#include <Base/Types.h>

namespace rocks::material {

// 사용자 출력 함수를 계산하는 빈도다(Docs/Design/MaterialSystem 6.11절 MS2d3).
enum class MaterialCustomOutputFrequency : uint8 {
    Pixel = 0,
    // 정점이다. 이전 프레임 함수도 함께 만든다(UE SF_Vertex + NeedsPreviousFrameEvaluation).
    Vertex = 1
};

} // namespace rocks::material
