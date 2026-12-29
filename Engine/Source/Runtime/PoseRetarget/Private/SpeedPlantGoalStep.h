#pragma once

#include "GoalChainBinding.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/RetargetGoalStep.h>
#include <PoseRetarget/SpeedPlantGoalSettings.h>
#include <PoseRetarget/SpeedPlantGoalStepSettings.h>

namespace rocks {

// 원본의 발이 멈춘 동안 목표를 땅의 그 자리에 붙든다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetSpeedPlantingOp).
class ROCKS_POSERETARGET_API SpeedPlantGoalStep final : public RetargetGoalStep {
public:
    // settings를 복사한 step이다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetGoalStep>> Make(const SpeedPlantGoalStepSettings& settings,
                                                    Allocator& allocator) noexcept;

    explicit SpeedPlantGoalStep(Allocator& allocator) noexcept
        : settings_(allocator), chains_(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetGoalBindContext& context) noexcept override;
    Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept override;
    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override;
    void Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept override;
    void Describe(const RetargetStepWork& work,
                  Span<RetargetRunInfo::Goal> goals) const noexcept override;
    const void* MemoryKind() const noexcept override;
    void CarryMemory(const RetargetGoalStep& before, RetargetStepWork& beforeWork,
                     RetargetStepWork& work) const noexcept override;

private:
    SpeedPlantGoalStepSettings settings_;
    Array<GoalChainBinding<SpeedPlantGoalSettings>> chains_;
};

} // namespace rocks
