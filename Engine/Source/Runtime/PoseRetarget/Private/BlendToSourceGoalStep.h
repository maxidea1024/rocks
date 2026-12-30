#pragma once

#include "GoalChainBinding.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/BlendToSourceGoalSettings.h>
#include <PoseRetarget/BlendToSourceGoalStepSettings.h>
#include <PoseRetarget/RetargetGoalStep.h>

namespace rocks {

// 목표를 원본 끝 본의 자리와 회전으로 섞는다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetBlendToSourceOp).
class ROCKS_POSERETARGET_API BlendToSourceGoalStep final : public RetargetGoalStep {
public:
    // settings를 복사한 step이다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetGoalStep>> Make(const BlendToSourceGoalStepSettings& settings,
                                                    Allocator& allocator) noexcept;

    explicit BlendToSourceGoalStep(Allocator& allocator) noexcept
        : settings_(allocator), chains_(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetGoalBindContext& context) noexcept override;
    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override;
    void Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept override;

private:
    BlendToSourceGoalStepSettings settings_;
    Array<GoalChainBinding<BlendToSourceGoalSettings>> chains_;
};

} // namespace rocks
