#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <PoseRetarget/RetargetStep.h>
#include <PoseRetarget/RootMotionStepSettings.h>

namespace rocks {

// 대상의 루트 본을 정하고, 골반과 사슬은 제자리에 둔다(Docs/Design/PoseRetarget 4.4절 — UE
// FIKRetargetRootMotionOp).
class ROCKS_POSERETARGET_API RootMotionStep final : public RetargetStep {
public:
    RootMotionStep(const RootMotionStepSettings& settings, Allocator& allocator) noexcept
        : settings_(settings), held_(allocator) {
    }

    // 오류: OutOfMemory.
    static Result<UniquePtr<RetargetStep>> Make(const RootMotionStepSettings& settings,
                                                Allocator& allocator) noexcept;

    Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetBindContext& context) noexcept override;
    Result<UniquePtr<RetargetStepWork>> CreateWork(Allocator& allocator) const noexcept override;
    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override;
    bool Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept override;

private:
    // 쓰는 본의 번호와, 리타깃 pose에서의 자리와 회전이다.
    struct Bone {
        uint32 index = 0;
        Vec3d position = Vec3d::Zero();
        Quatd rotation = Quatd::Identity();
    };

    bool FollowsPelvis() const noexcept {
        return settings_.motion == RootMotionSource::FollowTargetPelvis;
    }

    bool ReadsSource() const noexcept {
        return !FollowsPelvis() || settings_.height == RootHeightSource::CopySource;
    }

    Result<void> FindHeldBones(const RetargetBindContext& context, int32 pelvis) noexcept;
    // 새 루트다. 크기는 1이다.
    Transform3d MakeRoot(const RootMotionStepSettings& settings,
                         const RetargetFrame& frame) const noexcept;

    RootMotionStepSettings settings_;
    Bone source_;
    Bone root_;
    Bone pelvis_;
    // 루트를 옮겨도 제자리에 둘 본이다. 서로 조상이 아니다.
    Array<uint32> held_;
};

} // namespace rocks
