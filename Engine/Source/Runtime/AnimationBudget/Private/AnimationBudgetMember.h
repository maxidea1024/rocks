#pragma once

#include "AnimationBudgetPresence.h"

#include <AnimationBudget/AnimationBudgetPriority.h>

namespace rocks {

// 묶음에 든 컴포넌트 하나의 입력이다(Docs/Design/AnimationBudget 2.1절).
// AnimationBudgetEntry::Gather가 묶음의 값으로 모은다.
struct AnimationBudgetMember {
    AnimationBudgetPriority priority;
    AnimationBudgetPresence presence = AnimationBudgetPresence::Absent;
    // 묶음이 마지막으로 pose를 계산한 프레임에 이 컴포넌트의 Tick이 쓴 시간이다(ms). 아직 재지
    // 않았으면 isMeasured가 거짓이다.
    float costMs = 0.0f;
    bool isMeasured = false;
    // 간격과 상관없이 이번에 계산해 달라고 했다.
    bool poseRequested = false;
    // 일을 줄이라는 알림을 듣는 곳이 있다.
    bool canReduceWork = false;
};

} // namespace rocks
