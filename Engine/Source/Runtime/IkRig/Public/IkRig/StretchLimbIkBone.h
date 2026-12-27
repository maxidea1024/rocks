#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>

namespace rocks {

// 늘이기 솔버에서 본 하나를 미는 방향이다.
struct StretchLimbIkBone {
    Name bone;
    // 본의 축으로 적는다. 길이는 미는 거리에 곱한다.
    Vec3 squashDirection = Vec3::UnitZ();
};

} // namespace rocks
