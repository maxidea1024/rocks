#include "AnimationBudgetClock.h"

#include <Platform/Clock.h>

namespace rocks::detail {

namespace {

uint64 (*budgetTestClock)() noexcept = nullptr;

} // namespace

uint64 AnimationBudgetNow() noexcept {
    return budgetTestClock != nullptr ? budgetTestClock() : platform::MonotonicNanoseconds();
}

void SetAnimationBudgetClockForTesting(uint64 (*now)() noexcept) noexcept {
    budgetTestClock = now;
}

} // namespace rocks::detail
