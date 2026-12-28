#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <PoseRetarget/PelvisRetargetSettings.h>
#include <PoseRetarget/RetargetStep.h>

namespace rocks {

// 원본 골반의 움직임을 키 비율로 줄여 대상의 골반에 준다(Docs/Design/PoseRetarget 3.1절 — UE
// FIKRetargetPelvisMotionOp).
class ROCKS_POSERETARGET_API PelvisRetargetStep final : public RetargetStep {
public:
    explicit PelvisRetargetStep(const PelvisRetargetSettings& settings) noexcept
        : settings_(settings) {
    }

    Result<UniquePtr<RetargetStep>> CloneUnbound(Allocator& allocator) const noexcept override;
    Result<bool> Bind(RetargetBindContext& context) noexcept override;
    Result<UniquePtr<RetargetDrivenSettings>>
    CreateDrivenSettings(Allocator& allocator) const noexcept override;
    bool Run(RetargetFrame& frame, RetargetStepWork& work) const noexcept override;

private:
    // 리타깃 pose와 지금의 골반이다.
    struct Bone {
        uint32 index = 0;
        Vec3d position;
        Quatd rotation;
    };

    Quatd MakeRotation(const PelvisRetargetSettings& settings, const Quatd& source) const noexcept;
    // 비율로 옮긴 자리다. 바닥 맞추기까지 한다.
    Vec3d MovePosition(const PelvisRetargetSettings& settings, const Vec3d& source) const noexcept;
    // 가랑이의 높이를 맞춘 골반의 높이다. height는 맞추기 전의 높이다.
    double ConstrainHeight(const PelvisRetargetSettings& settings, double sourceHeight,
                           double height) const noexcept;

    PelvisRetargetSettings settings_;
    Bone source_;
    Bone target_;
    // 대상의 키 / 원본의 키다. 어느 쪽이든 골반이 바닥에 있으면 구하지 못하고 1이다.
    double heightRatio_ = 1.0;
    bool hasHeightRatio_ = false;
};

} // namespace rocks
