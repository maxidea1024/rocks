#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// 표면의 한 점이 반사하는 휘도의 표본 하나다. 발광은 들지 않는다.
struct BakeReflectedSample {
    Vec3 radiance;
    // 반투명 층이 넘친 광선 수다(IGN022).
    uint32 overflowRays = 0;
    // 거짓이면 음수·무한·NaN이 나와 버리는 표본이다(IGN020).
    bool isValid = true;
};

} // namespace rocks::ignis
