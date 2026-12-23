#pragma once

#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// texel 안의 표본점 하나다(Docs/Design/Ignis 14.10.6절). 위치는 장면 원점 기준 cm이고 법선은 앞면
// 쪽 단위 벡터다.
struct BakeTexelPoint {
    // 메시 삼각형 번호와 무게중심 좌표(둘째·셋째 정점의 몫)다.
    uint32 triangle = 0;
    float weightB = 0.0f;
    float weightC = 0.0f;
    Vec3 position;
    Vec3 geometricNormal;
    // 정점 법선을 보간한 값이다. 법선 맵은 넣지 않는다(런타임이 적용한다 — 결정 IGD73).
    Vec3 shadingNormal;
};

} // namespace rocks::ignis
