#pragma once

#include "IkRetargetWork.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <IkRig/IkRigBinding.h>
#include <IkRig/IkRigTemplate.h>
#include <PoseRetarget/RetargetGoalChain.h>
#include <PoseRetarget/RetargetGoalStep.h>
#include <PoseRetarget/RetargetIkChainSettings.h>
#include <PoseRetarget/RetargetLodLimit.h>
#include <PoseRetarget/RetargetStep.h>
#include <PoseRetarget/RetargetStepDrivers.h>

namespace rocks {

// 원본의 손과 발의 자리를 목표로 삼아 대상의 IK rig를 푼다(Docs/Design/PoseRetarget 4.1절 — UE
// FIKRetargetRunIKRigOp).
class ROCKS_POSERETARGET_API IkRetargetStep final : public RetargetStep {
public:
    // 목표를 고치는 step 하나다. 차례대로 돈다.
    struct GoalStep {
        // IK step의 목표 step 목록에서의 번호다.
        uint32 index = 0;
        int32 lodLimit = EveryRetargetLod;
        UniquePtr<RetargetGoalStep> step;
        // 매 프레임 바뀌는 칸이다. 없으면 비어 있다.
        SharedPtr<const RetargetStepDrivers> drivers = {};
    };

    // settings를 복사한 step이다. rig와 steps의 칸은 비어 있지 않아야 한다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetStep>> Make(Span<const RetargetIkChainSettings> settings,
                                                SharedPtr<const IkRigTemplate> rig,
                                                Array<GoalStep> steps,
                                                Allocator& allocator) noexcept;

    IkRetargetStep(SharedPtr<const IkRigTemplate> rig, Array<GoalStep> steps,
                   Allocator& allocator) noexcept;

    Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetBindContext& context) noexcept override;
    Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept override;
    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override;
    bool Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept override;
    Result<void> Describe(const RetargetStepWork& work, uint32 index,
                          RetargetRunInfo& out) const noexcept override;
    const void* MemoryKind() const noexcept override;
    void CarryMemory(const RetargetStep& before, RetargetStepWork& beforeWork,
                     RetargetStepWork& work) const noexcept override;

private:
    Result<void> BindRig(RetargetBindContext& context) noexcept;
    Result<void> BindChains(RetargetBindContext& context) noexcept;
    Result<void> BindGoalSteps(RetargetBindContext& context) noexcept;
    bool MoveGoalBones(RetargetFrame& frame, IkRetargetWork& work) const noexcept;
    bool FinishGoalSteps(RetargetFrame& frame, IkRetargetWork& work) const noexcept;
    void MakeGoals(RetargetGoalFrame& frame, const IkRetargetWork& work) const noexcept;
    bool Solve(RetargetFrame& frame, IkRetargetWork& work) const noexcept;

    Allocator* allocator_;
    SharedPtr<const IkRigTemplate> rig_;
    Array<RetargetIkChainSettings> settings_;
    // 연결하면 쉬는 것을 뺀다.
    Array<GoalStep> steps_;
    // 아래는 연결할 때 채운다. 목표 step이 chains_의 칸을 가리킨다.
    SharedPtr<const IkRigBinding> binding_;
    Array<RetargetGoalChain> chains_;
    // chains_마다의 설정이다.
    Array<RetargetIkChainSettings> chainSettings_;
};

} // namespace rocks
