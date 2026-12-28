#pragma once

#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>

namespace rocks {

// 풀기 전에 몸 전체를 목표 쪽으로 옮기고 돌리는 정도다(UE FRootPrePullSettings). 모두 0–1이고 축은
// component 공간이다.
ROCKS_STRUCT()
struct FullBodyIkRootPrePull {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Root", Min = 0, Max = 1) float positionAlpha = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Root", Min = 0, Max = 1) Vec3 positionAxisAlpha = Vec3::One();
    ROCKS_PROPERTY(Edit, Category = "Root", Min = 0, Max = 1) float rotationAlpha = 0.0f;
    // X, Y, Z 순서의 각도다.
    ROCKS_PROPERTY(Edit, Category = "Root", Min = 0, Max = 1) Vec3 rotationAxisAlpha = Vec3::One();
};

} // namespace rocks
