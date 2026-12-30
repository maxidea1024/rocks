#pragma once

#include <Base/NumericLimits.h>
#include <Core/Math/Vector3.h>

namespace rocks::ignis {

// 끝이 없는 광원(Directional·하늘)의 거리다. 그림자 광선은 장면의 최대 길이로 자른다.
inline constexpr float BakeInfiniteDistance = NumericLimits<float>::Max();

// 광원 위 한 점을 고른 결과다. 광원을 빗나갔으면 radianceOverPdf가 0이다.
struct BakeLightSample {
    // 표본점에서 광원으로 가는 단위 벡터와 거리(cm)다.
    Vec3 direction;
    float distance = 0.0f;
    // 휘도 / pdf(RGB)다.
    Vec3 radianceOverPdf;
    // 입체각 기준 확률 밀도다. isDelta면 뜻이 없다.
    float pdf = 0.0f;
    // 크기가 없는 광원이다. 방향 표본으로는 닿을 수 없으므로 MIS 가중이 1이다.
    bool isDelta = false;
};

} // namespace rocks::ignis
