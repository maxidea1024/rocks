// 줄마다의 변위 값을 읽는다(Docs/Design/Polyte 9.4절). polyteDisplacement를 선언하는 파라미터 묶음을 먼저 include한다.
#pragma once

#include "/Engine/Private/Polyte/PolyteDisplacement.rsh"
#include "/Engine/Shared/PolyteTessellationLayout.h"

struct PolyteDisplacementUse {
    PolyteDisplacementRow displacement;
    // 거리 1 cm에 있는 1 cm를 나누는 토막 수다. 0이면 나누지 않는다.
    float scale;
    float nearDepth;
    bool isShadow;
};

PolyteDisplacementUse LoadPolyteDisplacement(uint row) {
    const float4 values = polyteDisplacement[row * PolyteDisplacementFloat4Count];
    const float4 use = polyteDisplacement[row * PolyteDisplacementFloat4Count + 1u];
    PolyteDisplacementUse result;
    result.displacement.magnitude = values.x;
    result.displacement.center = values.y;
    result.displacement.fadeStart = values.z;
    result.displacement.fadeEnd = values.w;
    result.scale = use.x;
    result.nearDepth = use.y;
    result.isShadow = use.z != 0.0;
    return result;
}

// 줄 하나를 여러 view가 함께 쓰면 표에는 거리 1 cm에 있는 1 cm가 픽셀 하나인 view의 값이 있다. 그것을 view의 값으로 바꾼다.
// pixelsPerCentimeter는 거리 1 cm에 있는 1 cm의 픽셀 수, nearDepth는 가까운 평면(cm, 직교면 1)이다.
PolyteDisplacementUse PolyteDisplacementInView(PolyteDisplacementUse use, float pixelsPerCentimeter, float nearDepth) {
    use.displacement.fadeStart *= pixelsPerCentimeter;
    use.displacement.fadeEnd *= pixelsPerCentimeter;
    use.scale *= pixelsPerCentimeter;
    use.nearDepth = nearDepth;
    return use;
}
