#pragma once

#include "GoalChainBinding.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/ScaleGoalSettings.h>
#include <PoseRetarget/ScaleGoalStepSettings.h>
#include <PoseRetarget/RetargetGoalStep.h>

namespace rocks {

// 목표의 자리에 수직, 수평, 사슬 방향으로 곱한다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetScaleGoalsOp).
class ROCKS_POSERETARGET_API ScaleGoalStep final : public RetargetGoalStep {
public:
    // settings를 복사한 step이다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetGoalStep>> Make(const ScaleGoalStepSettings& settings,
                                                    Allocator& allocator) noexcept;

    explicit ScaleGoalStep(Allocator& allocator) noexcept
        : settings_(allocator), chains_(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetGoalBindContext& context) noexcept override;
    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override;
    void Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept override;

private:
    ScaleGoalStepSettings settings_;
    Array<GoalChainBinding<ScaleGoalSettings>> chains_;
};

} // namespace rocks
