#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 골반 step이 다른 step에 넘기는 값이다(Docs/Design/PoseRetarget 3.1절). 골반 step이 없으면
// 처음 값이다.
struct RetargetPelvisMotion {
    // 원본의 자리를 대상의 크기로 바꾸는 비율이다. 연결할 때 정해, 골반 step이 LOD로 쉬거나 뒤에
    // 있어도 같다.
    Vec3d scale = Vec3d::One();
    // 비율로 옮긴 골반을 설정으로 더 옮긴 거리다(cm).
    Vec3d correction = Vec3d::Zero();
    // correction을 IK 목표가 따라가는 정도다. 축마다 0–1이다.
    Vec3d ikFollow = Vec3d::Zero();
};

} // namespace rocks
