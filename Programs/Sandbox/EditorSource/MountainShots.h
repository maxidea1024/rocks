#pragma once

#include "MountainView.h"
#include "MountainViewKind.h"

namespace sandbox::mountain {

// 산맥 장면의 카메라와 해다. 해를 전경에 맞춰 정하고, 나머지 카메라는 그 해가 드는 곳에서 고른다.
struct MountainShots {
    // MountainViewKind 번호다.
    MountainView views[MountainViewCount];
    // 햇빛이 나아가는 방향이다(엔진 Rotator의 각도).
    double sunPitch = 0.0;
    double sunYaw = 0.0;
};

} // namespace sandbox::mountain
