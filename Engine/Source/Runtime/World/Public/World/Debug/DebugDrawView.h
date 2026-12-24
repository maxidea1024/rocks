#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 디버그 그리기 공급자(DebugDrawSource)가 받는 view다.
struct DebugDrawView {
    // 카메라의 월드 위치(cm)다.
    Vec3d location;
};

} // namespace rocks
