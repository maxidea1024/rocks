#pragma once

#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>

namespace rocks {

// StateTreeMakeTransformPropertyFunction의 입력과 결과다.
ROCKS_STRUCT()
struct StateTreeMakeTransformPropertyFunctionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Parameter") Vec3d translation;
    ROCKS_PROPERTY(Edit, Category = "Parameter") Quatd rotation;
    ROCKS_PROPERTY(BindOutput) Transform transform;
};

} // namespace rocks
