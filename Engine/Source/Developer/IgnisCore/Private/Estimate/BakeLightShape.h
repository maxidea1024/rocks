#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// 광원 모양 하나를 고르거나 맞힌 결과다. 색과 감쇠를 곱하기 전이다. 닿지 않았으면 isHit이 거짓이고
// 나머지는 뜻이 없다.
struct BakeLightShape {
    bool isHit = false;
    Vec3d direction;
    double distance = 0.0;
    // 광원 색 1의 휘도다.
    double radiance = 0.0;
    // 1 / pdf(입체각)다. 0이면 크기가 없는 광원이다.
    double inversePdf = 0.0;
    // 광원 색 1의 휘도 / pdf다.
    double radianceOverPdf = 0.0;
};

} // namespace rocks::ignis
