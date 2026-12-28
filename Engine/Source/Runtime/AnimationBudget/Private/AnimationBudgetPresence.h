#pragma once

#include <Base/Types.h>

namespace rocks {

// 이번 프레임에 배분에 넣을지다(Docs/Design/AnimationBudget 2.3절). 묶음은 가장 큰 값을 쓴다.
enum class AnimationBudgetPresence : uint8 {
    // Tick이 꺼졌거나, 화면 밖이고 후보도 아니다. pose를 계산하지 않는다.
    Absent = 0,
    // 화면 밖이지만 계산할 후보다. 중요한 차례로 정한 수만 넣는다.
    OffScreen,
    // 화면에 있거나, 화면 밖에서도 pose가 필요하다고 정해져 있다.
    OnScreen,
};

} // namespace rocks
