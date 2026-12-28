#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <PoseRetarget/PinBoneSettings.h>
#include <PoseRetarget/RetargetStep.h>

namespace rocks {

// 본을 다른 본에 맞춘다(Docs/Design/PoseRetarget 4.3절 — UE FIKRetargetPinBoneOp).
class ROCKS_POSERETARGET_API PinBoneStep final : public RetargetStep {
public:
    // settings를 복사한 step이다. 오류: OutOfMemory.
    static Result<UniquePtr<RetargetStep>> Make(const PinBoneSettings& settings,
                                                Allocator& allocator) noexcept;

    explicit PinBoneStep(Allocator& allocator) noexcept : settings_(allocator), pins_(allocator) {
    }

    Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetBindContext& context) noexcept override;
    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override;
    bool Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept override;

private:
    struct Pin {
        uint32 from = 0;
        uint32 to = 0;
        // 없으면 −1이고, 메시의 원점이 부모다.
        int32 fromParent = -1;
        int32 toParent = -1;
        // 리타깃 pose에서 from에서 본 to의 자리와 회전이다.
        Vec3d offset = Vec3d::Zero();
        Quatd rotationOffset = Quatd::Identity();
        // 리타깃 pose에서 부모까지의 거리다(cm).
        double fromLength = 0.0;
        double toLength = 0.0;
    };

    bool ReadsSource() const noexcept {
        return settings_.fromSide == RetargetSide::Source;
    }

    // from을 찾을 쪽의 component 변환이다. bone이 −1이면 메시의 원점이다.
    Transform3d FromTransform(const RetargetFrame& frame, int32 bone) const noexcept;
    Vec3d MakePosition(const RetargetFrame& frame, const Pin& pin) const noexcept;

    PinBoneSettings settings_;
    Array<Pin> pins_;
};

} // namespace rocks
