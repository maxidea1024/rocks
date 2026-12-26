#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 구간을 자를 때 자르는 평면 위에 생긴 선 하나다(컴포넌트 공간 cm). 방향에는 뜻이 없다.
struct SectionSliceEdge {
    Vec3 start;
    Vec3 end;
};

} // namespace rocks
