#pragma once

#include <Base/Types.h>

namespace rocks {

// 닿은 자리 둘레의 법선을 섞는 방법이다(Docs/Design/Foliage 9.5절 — UE AverageNormal).
struct FoliageNormalSampling {
    // 둘레의 원(월드 XY)의 반지름(cm)이다. 식생의 밑동 반지름을 쓴다.
    double radius = 0.0;
    int32 sampleCount = 0;
    // 처음 닿은 컴포넌트의 법선만 섞는다.
    bool singleComponent = true;
    // 둘레의 광선을 양쪽으로 늘릴 길이(cm)다. 짧은 광선으로 바닥을 찾았으면 반지름의 두 배를 준다.
    // 그러지 않으면 비탈에서 둘레가 모두 빗나간다.
    double extension = 0.0;
};

} // namespace rocks
