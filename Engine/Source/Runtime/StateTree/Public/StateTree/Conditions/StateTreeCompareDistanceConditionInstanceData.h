#pragma once

#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>

namespace rocks {

// StateTreeCompareDistanceCondition의 입력이다(binding이 닿는다).
ROCKS_STRUCT()
struct StateTreeCompareDistanceConditionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) Vec3d source;
    ROCKS_PROPERTY(Edit, Category = "Parameter") Vec3d target;
    // cm다. 제곱해 견주므로 음수는 양수와 같다(UE와 같다).
    ROCKS_PROPERTY(Edit, Category = "Parameter") double distance = 0.0;
};

} // namespace rocks
