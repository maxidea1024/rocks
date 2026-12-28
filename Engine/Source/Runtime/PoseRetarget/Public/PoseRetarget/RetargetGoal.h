#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 한 프레임에서 IK 목표 하나가 갈 자리다. 공간은 대상의
// component다(Docs/Design/PoseRetarget 4.1절).
struct RetargetGoal {
    Vec3d position = Vec3d::Zero();
    // 길이가 1이다.
    Quatd rotation;
    // 풀 때 대상 본에서 목표로 가는 비율이다(0–1).
    float positionAlpha = 1.0f;
    float rotationAlpha = 1.0f;
    // 거짓이면 이 목표가 없는 것처럼 푼다.
    bool isEnabled = false;
};

} // namespace rocks
