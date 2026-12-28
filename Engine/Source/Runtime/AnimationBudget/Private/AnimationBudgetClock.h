#pragma once

#include <Base/Types.h>

namespace rocks::detail {

// 컴포넌트의 Tick이 쓴 시간을 재는 시계다(ns).
uint64 AnimationBudgetNow() noexcept;

// 시계를 시험이 정한 것으로 바꾼다. null이면 되돌린다. 제품 코드는 부르지 않는다. 실제로 걸린
// 시간에 기대지 않고 비용을 정한다.
//
//   detail::SetAnimationBudgetClockForTesting([]() noexcept { return fakeNow += TickCost; });
//
// 스레드: 게임 스레드 전용이다.
ROCKS_ANIMATIONBUDGET_API void SetAnimationBudgetClockForTesting(uint64 (*now)() noexcept) noexcept;

} // namespace rocks::detail
