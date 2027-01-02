#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 굵기를 다시 정하는 법이다(Docs/Design/Foliage 15.4절 — UE EPVRecomputePointScaleMode).
ROCKS_ENUM()
enum class PlantRadiusMode : uint8 {
    // 밑동의 굵기를 정하고 끝으로 갈수록 곡선을 따라 가늘게 한다.
    TrunkRadius,
    // 그 식물의 가장 굵은 값을 밑동의 굵기로 삼는다.
    ScaleThickest,
    // 지금 굵기에서 튀는 값을 버리고 부드럽게 잇는다.
    SmoothTaper
};

} // namespace rocks::plant
