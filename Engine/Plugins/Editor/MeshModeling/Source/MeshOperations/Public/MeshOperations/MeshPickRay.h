#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// 포인터 둘레의 요소를 집는 광선이다(Docs/Design/MeshModeling 7.2절). 광선에서
// reach + slope × (origin에서의 거리) 안에 있으면 닿은 것이다. 원근이면 slope만, 직교면 reach만
// 쓴다.
struct MeshPickRay {
    Vec3d origin{};
    // 단위 벡터다.
    Vec3d direction{};
    double slope = 0.0;
    double reach = 0.0;
};

} // namespace rocks
