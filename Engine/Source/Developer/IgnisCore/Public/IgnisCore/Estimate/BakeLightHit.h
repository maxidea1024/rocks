#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// 고른 방향에 광원이 있는지 본 결과다. 닿음과 pdf는 따로다: pdf 0은 광원 표본으로 뽑을 수 없는
// 방향이라는 뜻이고, 그때 방향 표본의 MIS 가중은 1이다(Docs/Design/Ignis 14.10.7절).
struct BakeLightHit {
    bool isHit = false;
    Vec3 radiance;
    float pdf = 0.0f;
    float distance = 0.0f;
};

} // namespace rocks::ignis
