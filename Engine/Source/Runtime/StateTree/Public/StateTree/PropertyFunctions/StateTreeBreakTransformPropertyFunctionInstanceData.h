#pragma once

#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>

namespace rocks {

// StateTreeBreakTransformPropertyFunction의 입력과 결과다.
ROCKS_STRUCT()
struct StateTreeBreakTransformPropertyFunctionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Parameter") Transform transform;
    ROCKS_PROPERTY(BindOutput) Vec3d translation;
    ROCKS_PROPERTY(BindOutput) Quatd rotation;
};

} // namespace rocks
