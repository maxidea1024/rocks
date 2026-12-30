#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 막대의 한 점을 목표로 당기는 것이다. 켜진 목표마다 하나다.
struct FullBodyIkPin {
    bool isActive = false;
    // 목표의 사슬이 끝나는 막대다. 끌 사슬이 없으면 −1이다.
    int32 chainRoot = -1;
    Vec3d inputPosition = Vec3d::Zero();
    Vec3d target = Vec3d::Zero();
    Quatd targetRotation;
    // 당기는 막대의 축에서 본 목표 본의 자리다.
    Vec3d offset = Vec3d::Zero();
    // 입력 pose에서 풀 부모까지의 거리다.
    double length = 0.0;
    // 입력 pose에서 chainRoot의 가운데까지의 곧은 거리와, 그 본까지 뼈를 따라간 길이다.
    double chainLength = 0.0;
    double chainReach = 0.0;
};

} // namespace rocks
