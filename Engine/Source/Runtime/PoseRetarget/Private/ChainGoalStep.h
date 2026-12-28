#pragma once

#include "GoalChainBinding.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/ChainGoalSettings.h>
#include <PoseRetarget/ChainGoalStepSettings.h>
#include <PoseRetarget/RetargetGoalStep.h>

namespace rocks {

// 사슬에서 목표를 처음부터 다시 구하며 원본과 섞고 옮긴다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetIKChainsOp).
class ROCKS_POSERETARGET_API ChainGoalStep final : public RetargetGoalStep {
public:
    // settings를 복사한 step이다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetGoalStep>> Make(const ChainGoalStepSettings& settings,
                                                    Allocator& allocator) noexcept;

    explicit ChainGoalStep(Allocator& allocator) noexcept
        : settings_(allocator), chains_(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetGoalBindContext& context) noexcept override;
    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override;
    void Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept override;

private:
    ChainGoalStepSettings settings_;
    Array<GoalChainBinding<ChainGoalSettings>> chains_;
};

} // namespace rocks
