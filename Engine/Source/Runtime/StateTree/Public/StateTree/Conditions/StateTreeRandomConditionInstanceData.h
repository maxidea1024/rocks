#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// StateTreeRandomCondition의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeRandomConditionInstanceData {
    ROCKS_GENERATED_BODY()

    // 참일 확률이다. 0 이하는 늘 거짓, 1 이상은 늘 참이다.
    ROCKS_PROPERTY(Edit, Category = "Parameter", Min = 0, Max = 1) float threshold = 0.5f;
};

} // namespace rocks
