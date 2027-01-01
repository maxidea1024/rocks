#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 구 모양 붓 하나다(Docs/Design/Foliage 9.7절). 면에 닿은 자리에 놓인다.
struct FoliageBrush {
    // 붓의 가운데(월드 cm)와, 그 자리 면의 단위 법선이다. 선분은 법선 방향으로 붓을 뚫는다.
    Vec3d center{};
    Vec3d normal{0.0, 0.0, 1.0};
    // cm다.
    double radius = 0.0;
    // 펜을 누르는 힘(0–1)이다. 한 번에 더하거나 빼는 수에 곱한다.
    float pressure = 1.0f;
};

} // namespace rocks
