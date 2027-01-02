#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 놓은 것을 돌릴 쪽이다(UE EPVAimVectorType와 EPVFaceVectorType).
ROCKS_ENUM()
enum class PlantOrientationKind : uint8 {
    // 정한 축 쪽이다.
    Axis,
    // 정한 축에 수직인 면으로 눕힌다.
    AxisFlatten,
    // 가지의 위쪽이다.
    BranchUp,
    // 가지의 위쪽에 수직인 면으로 눕힌다.
    BranchUpFlatten,
    // 가지가 뻗는 쪽이다.
    BranchDirection,
    // 가장 밝은 쪽이다.
    LightOptimal,
    // 그다음으로 밝은 쪽이다.
    LightAvoid
};

} // namespace rocks::plant
