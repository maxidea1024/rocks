#pragma once

#include "Sequence.h"

namespace breakwater {

// 루트 위치(cm)와 회전(도), 같은 시간의 추적 카메라다. 날개·목·꼬리는 골격 클립이 맡는다.
struct DragonPose {
    double forward, right, height;
    double pitch, yaw, roll;
    Shot camera;
};

inline constexpr double DragonPeriod = 72.0;
DragonPose DragonAt(double seconds) noexcept;

} // namespace breakwater
