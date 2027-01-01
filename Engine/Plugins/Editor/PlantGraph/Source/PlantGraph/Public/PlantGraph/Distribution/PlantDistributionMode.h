#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 가지에 놓을 자리를 정하는 법이다(UE EPVDistributionSettingsMode).
ROCKS_ENUM()
enum class PlantDistributionMode : uint8 {
    // 자랄 때 남은 호르몬이 적은 어린 쪽에 놓는다.
    Hormone,
    // 곡선과 비율로 놓는다.
    Parametric
};

} // namespace rocks::plant
