#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 놓을 면을 찾을 선분(월드 공간, cm)이다. start에서 end로 간다.
struct FoliageTraceSegment {
    Vec3d start{};
    Vec3d end{};
};

} // namespace rocks
