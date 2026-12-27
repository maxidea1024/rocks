#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace sandbox::mountain {

// 산맥을 보는 카메라 하나다. 자리는 격자의 (0, 0) 모서리에서 잰 미터이고, 각도는 엔진의 Rotator와
// 같다(pitch는 위가 +, yaw 0은 +X, 90은 +Y).
struct MountainView {
    rocks::Vec3d eye;
    double pitch = 0.0;
    double yaw = 0.0;
    // 가로 시야(도)다.
    double fieldOfView = 90.0;
};

} // namespace sandbox::mountain
