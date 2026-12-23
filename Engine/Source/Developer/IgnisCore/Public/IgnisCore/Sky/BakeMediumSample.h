#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// 광선의 한 구간에 있는 매질(대기·안개)이 내는 빛과 남기는 몫이다.
struct BakeMediumSample {
    // 구간에서 시작점 쪽으로 산란한 휘도다.
    Vec3 scattering;
    // 구간의 끝에서 온 빛이 남는 비율이다.
    Vec3 transmittance{1.0f, 1.0f, 1.0f};
};

} // namespace rocks::ignis
