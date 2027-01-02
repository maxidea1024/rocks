#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>

namespace rocks::plant {

// 화면에 들어온 점 하나다.
struct PlantPickedPoint {
    // 점이 끝점인 선의 번호다(PlantPreviewDraft::branches).
    uint32 line = 0;
    // viewport의 물리 픽셀이다.
    Vec2d pixel{};
    // 눈에서 점까지의 거리의 제곱이다.
    double distance = 0.0;
};

} // namespace rocks::plant
