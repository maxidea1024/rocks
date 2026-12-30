#pragma once

#include <Base/Types.h>

namespace rocks {

// 간격을 억지로 정해 보간과 건너뛰기의 모양을 눈으로 보는 디버그
// 설정이다(Docs/Design/AnimationBudget 4장, UE a.Budget.Debug.Force*). neverSkip인 묶음은 그대로
// 둔다.
struct AnimationBudgetForce {
    // 모든 묶음의 간격이다. 0이면 이 구조체를 쓰지 않는다.
    int32 rate = 0;
    // 보간한다. 거짓이면 다음 계산까지 그대로 둔다.
    bool interpolates = false;
    // 일을 줄인 채로 둔다. 거짓이면 모두 되돌린다.
    bool reducesWork = false;

    bool IsActive() const noexcept {
        return rate > 0;
    }
};

} // namespace rocks
