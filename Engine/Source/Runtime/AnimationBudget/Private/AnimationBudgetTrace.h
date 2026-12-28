#pragma once

#include <AnimationBudget/AnimationBudgetStats.h>

namespace rocks {

// 배분 한 번의 결과를 Trace의 카운터로 남긴다(Docs/Design/AnimationBudget 4장). 카운터는
// 프로세스에 하나씩이라, World가 여럿이면 마지막에 배분한 것이 보인다.
void TraceAnimationBudget(const AnimationBudgetStats& stats) noexcept;

} // namespace rocks
