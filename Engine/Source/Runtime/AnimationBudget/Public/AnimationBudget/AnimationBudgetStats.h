#pragma once

#include <Base/Types.h>

namespace rocks {

// 한 프레임의 배분 결과를 요약한 값이다(Docs/Design/AnimationBudget 3.3절).
struct AnimationBudgetStats {
    // 배분에 넣은 묶음의 수다. leader pose로 이어진 컴포넌트는 하나로 센다. 아래 셋의 합이다.
    uint32 planned = 0;
    // 간격이 1인 것, 보간하는 것, 계산 사이에 그대로 두는 것의 수다.
    uint32 fullRate = 0;
    uint32 interpolated = 0;
    uint32 skipping = 0;
    // 이번 프레임에 pose를 계산하는 것의 수다.
    uint32 evaluated = 0;
    // 일을 줄인 채인 것의 수다(화면 밖 포함).
    uint32 reducedWork = 0;
    // 계산 한 번의 평균 시간(ms)과 이번 프레임에 할 수 있는 계산의 수다.
    float workUnitMs = 0.0f;
    float workUnitBudget = 0.0f;
    // 필요한 계산의 수를 할 수 있는 수로 나눈 값을 시간에 걸쳐 부드럽게 한 것이다. 1보다 크면
    // 예산이 모자란다.
    float pressure = 0.0f;
    // 급하게 일을 줄이는 중이다.
    bool isEmergency = false;
};

} // namespace rocks
