#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// StateTreeConstantConsideration의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeConstantConsiderationInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Parameter", Min = 0, Max = 1) float constant = 0.0f;
};

} // namespace rocks
