#pragma once

#include "GoalChainBinding.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/OffsetGoalSettings.h>
#include <PoseRetarget/OffsetGoalStepSettings.h>
#include <PoseRetarget/RetargetGoalStep.h>

namespace rocks {

// 목표를 메시의 축과 목표의 축으로 옮기고 돌린다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetOffsetGoalsOp).
class ROCKS_POSERETARGET_API OffsetGoalStep final : public RetargetGoalStep {
public:
    // settings를 복사한 step이다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetGoalStep>> Make(const OffsetGoalStepSettings& settings,
                                                    Allocator& allocator) noexcept;

    explicit OffsetGoalStep(Allocator& allocator) noexcept
        : settings_(allocator), chains_(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetGoalBindContext& context) noexcept override;
    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override;
    void Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept override;

private:
    OffsetGoalStepSettings settings_;
    Array<GoalChainBinding<OffsetGoalSettings>> chains_;
};

} // namespace rocks
