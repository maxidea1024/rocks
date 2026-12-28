#pragma once

#include <ControlRig/RigRbfInputType.h>
#include <ControlRig/RigRbfKernel.h>
#include <ControlRig/RigRbfRotationDistance.h>
#include <ControlRig/RigRbfVectorDistance.h>
#include <Meta/Annotations.h>

namespace rocks {

// RBF Interpolate 노드의 속성이다(Docs/Design/ControlRig 14.4절).
ROCKS_STRUCT()
struct RigRbfInterpolateProperties {
    ROCKS_GENERATED_BODY()

    // Input과 Targets 핀의 타입이다.
    ROCKS_PROPERTY(Edit, Category = "Input", DisplayName = "Input Type")
    RigRbfInputType inputType = RigRbfInputType::Quaternion;
    // Input Type이 Quaternion일 때 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Input", DisplayName = "Rotation Distance")
    RigRbfRotationDistance rotationDistance = RigRbfRotationDistance::ArcLength;
    // Input Type이 Vector일 때 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Input", DisplayName = "Vector Distance")
    RigRbfVectorDistance vectorDistance = RigRbfVectorDistance::Euclidean;
    ROCKS_PROPERTY(Edit, Category = "Falloff")
    RigRbfKernel kernel = RigRbfKernel::Gaussian;
};

} // namespace rocks
