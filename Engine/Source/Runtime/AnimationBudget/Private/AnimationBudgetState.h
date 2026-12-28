#pragma once

#include "AnimationBudgetDebugText.h"
#include "AnimationBudgetGroups.h"
#include "AnimationBudgetPlanner.h"
#include "AnimationBudgetViewers.h"

#include <Core/Memory/Allocator.h>

namespace rocks::detail {

// AnimationBudgetSubsystem이 지니는 비공개 상태다.
struct AnimationBudgetState {
    AnimationBudgetState(Allocator& allocator, World& world,
                         AnimationBudgetSubsystem& budget) noexcept
        : groups(allocator), planner(allocator), viewers(allocator), debugText(world, budget) {
    }

    AnimationBudgetGroups groups;
    AnimationBudgetPlanner planner;
    AnimationBudgetViewers viewers;
    AnimationBudgetDebugText debugText;
};

} // namespace rocks::detail
