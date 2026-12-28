#pragma once

#include "PlantedGoal.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/RetargetStepWork.h>

namespace rocks {

// 발 고정 step이 캐릭터마다 갖는 것이다.
class SpeedPlantGoalWork final : public RetargetStepWork {
public:
    explicit SpeedPlantGoalWork(Allocator& allocator) noexcept : goals(allocator) {
    }

    void Forget() noexcept override {
        for (PlantedGoal& goal : goals) {
            goal.Forget();
        }
    }

    // step의 사슬과 같은 차례다.
    Array<PlantedGoal> goals;
};

} // namespace rocks
