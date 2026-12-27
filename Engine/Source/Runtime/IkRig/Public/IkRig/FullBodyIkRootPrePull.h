#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 풀기 전에 몸 전체를 목표 쪽으로 옮기고 돌리는 정도다(UE FRootPrePullSettings). 모두 0–1이고 축은
// component 공간이다.
struct FullBodyIkRootPrePull {
    float positionAlpha = 1.0f;
    Vec3 positionAxisAlpha = Vec3::One();
    float rotationAlpha = 0.0f;
    // X, Y, Z 순서의 각도다.
    Vec3 rotationAxisAlpha = Vec3::One();
};

} // namespace rocks
