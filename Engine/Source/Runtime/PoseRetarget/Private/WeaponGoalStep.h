#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/RetargetGoalStep.h>
#include <PoseRetarget/WeaponGoalStepSettings.h>

namespace rocks {

// 두 손의 목표를 무기에 딸린 IK 본에 맞춘다(Docs/Design/PoseRetarget 4.2절 — UE
// FIKRetargetWeaponGoalOp).
class ROCKS_POSERETARGET_API WeaponGoalStep final : public RetargetGoalStep {
public:
    WeaponGoalStep(const WeaponGoalStepSettings& settings, Allocator& allocator) noexcept
        : settings_(settings), scaledBones_(allocator) {
    }

    Result<UniquePtr<RetargetGoalStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetGoalBindContext& context) noexcept override;
    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override;
    bool MoveBones(RetargetFrame& frame, RetargetStepWork& work) const noexcept override;
    void Run(RetargetGoalFrame& frame, RetargetStepWork& work) const noexcept override;

private:
    // 크기를 정하는 본과 리타깃 pose에서의 크기다.
    struct ScaledBone {
        uint32 bone = 0;
        Vec3d scale = Vec3d::One();
    };

    // 한 손에서 목표를 섞을 자리다. ikBone이 음수면 섞지 않는다.
    struct Hand {
        uint32 goal = 0;
        int32 ikBone = -1;
    };

    Result<void> BindScaledBones(RetargetGoalBindContext& context, int32 gun) noexcept;
    // bone에 놓인 목표를 찾는다. 없으면 까닭을 적고 섞지 않는 손을 준다.
    static Hand BindHand(RetargetGoalBindContext& context, uint32 bone, int32 ikBone) noexcept;

    bool SnapsGun() const noexcept {
        return gunBone_ >= 0;
    }

    WeaponGoalStepSettings settings_;
    // 부모가 자식보다 앞이다.
    Array<ScaledBone> scaledBones_;
    // 두 손 사이로 옮길 본과 두 손이다. 옮기지 않으면 gunBone_이 음수다.
    int32 gunBone_ = -1;
    uint32 leftHand_ = 0;
    uint32 rightHand_ = 0;
    // 왼손, 오른손이다.
    Hand hands_[2];
};

} // namespace rocks
