#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// SolveCcdIk가 돌리는 관절이다.
struct CcdIkJoint {
    Vec3d position;
    // 단위여야 한다.
    Quatd rotation;
    // 앞 관절을 기준으로 돈 각을 모두 더한 것이다(라디안). 되돌아간 것도 더한다. 0에서 시작한다.
    double turned = 0.0;
};

} // namespace rocks
