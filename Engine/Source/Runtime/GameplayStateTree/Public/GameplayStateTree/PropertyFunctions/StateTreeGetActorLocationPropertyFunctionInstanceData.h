#pragma once

#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

// StateTreeGetActorLocationPropertyFunction의 입력과 결과다.
ROCKS_STRUCT()
struct StateTreeGetActorLocationPropertyFunctionInstanceData {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Input", BindInput) WeakObjectRef<Actor> input;
    ROCKS_PROPERTY(BindOutput) Vec3d output;
};

} // namespace rocks
