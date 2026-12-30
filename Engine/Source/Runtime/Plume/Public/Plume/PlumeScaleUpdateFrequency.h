#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 규모 판정 빈도다(UE ENiagaraScalabilityUpdateFrequency, 11.3절).
ROCKS_ENUM()
enum class PlumeScaleUpdateFrequency : uint8 {
    // 생성 때 한 번만 판정한다(UE 기본).
    SpawnOnly = 0,
    Low = 1,
    Medium = 2,
    High = 3,
    // 매 프레임 판정한다.
    Continuous = 4,
};

} // namespace rocks
