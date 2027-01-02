#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 화면의 한 점에서 월드로 나가는 반직선이다(ScreenCanvas::Deproject).
struct ScreenRay {
    // 카메라의 가까운 면 위의 시작점이다(cm).
    Vec3d start{};
    // 길이 1인 방향이다.
    Vec3d direction{};
};

} // namespace rocks
