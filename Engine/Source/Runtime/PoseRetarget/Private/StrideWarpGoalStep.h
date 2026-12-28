#pragma once

#include "GoalChainBinding.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/RetargetChain.h>
#include <PoseRetarget/RetargetGoalStep.h>
#include <PoseRetarget/RetargetSkeleton.h>
#include <PoseRetarget/StrideWarpGoalSettings.h>
#include <PoseRetarget/StrideWarpGoalStepSettings.h>

namespace rocks {

// 목표를 캐릭터의 앞뒤와 옆으로 벌린다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetStrideWarpingOp).
class ROCKS_POSERETARGET_API StrideWarpGoalStep final : public RetargetGoalStep {
public:
    // settings를 복사한 step이다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetGoalStep>> Make(const StrideWarpGoalStepSettings& settings,
                                                    Allocator& allocator) noexcept;

    explicit StrideWarpGoalStep(Allocator& allocator) noexcept
        : settings_(allocator), chains_(allocator), starts_(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetGoalBindContext& context) noexcept override;
    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override;
    void Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept override;

private:
    // 몸이 리타깃 pose에서 지금까지 움직인 것이다. 수평만 본다.
    struct BodyMotion {
        // 방향을 볼 것이 이번 pose에 있는지다.
        bool isKnown = false;
        Vec3d startCenter = Vec3d::Zero();
        Vec3d center = Vec3d::Zero();
        Quatd turn;
    };

    // 리타깃 pose에서 목표가 있던 곳이다.
    struct Start {
        Vec3d position = Vec3d::Zero();
        // 메시의 가운데 선의 어느 옆인지다: −1, 0, 1.
        double side = 0.0;
    };

    BodyMotion FindBody(const RetargetGoalFrame& frame,
                        const RetargetStepWork& work) const noexcept;
    BodyMotion FindBodyFromGoals(const RetargetGoalFrame& frame,
                                 const RetargetStepWork& work) const noexcept;
    // chains_[index]의 목표를 미는지다.
    bool UsesGoal(const RetargetGoalFrame& frame, const RetargetStepWork& work,
                  usize index) const noexcept;
    BodyMotion FindBodyFromChain(const RetargetGoalFrame& frame) const noexcept;
    BodyMotion FindBodyFromBone(const IkPose& pose, uint32 bone) const noexcept;

    StrideWarpGoalStepSettings settings_;
    Array<GoalChainBinding<StrideWarpGoalSettings>> chains_;
    // chains_와 같은 차례다.
    Array<Start> starts_;
    // 둘 다 연결보다 오래 산다.
    const RetargetSkeleton* target_ = nullptr;
    const RetargetChain* directionChain_ = nullptr;
};

} // namespace rocks
