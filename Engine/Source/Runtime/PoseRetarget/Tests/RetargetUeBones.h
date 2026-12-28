#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <PoseRetarget/PinBoneSettings.h>

// UE 5.8의 본 고정 op와 회전 필터의 식을 옮긴 시험용 함수다(Docs/Design/PoseRetarget 5.6절). 우리
// 코드를 부르지 않는다.
namespace rocks::retarget_test {

// 부모가 없는 본의 부모는 항등이다. rest는 리타깃 pose다.
struct UePinInput {
    Transform3d from;
    Transform3d fromParent;
    Transform3d fromRest;
    Transform3d fromParentRest;
    Transform3d to;
    Transform3d toParent;
    Transform3d toRest;
    Transform3d toParentRest;
};

// FIKRetargetPinBoneOp::GetNewBoneTransform과 Run의 앞부분이다. UE와 달리 크기는 from의 것에
// scaleOffset을 곱한다(1.5절).
Transform3d PinBoneLikeUe(const UePinInput& input, const PinBoneSettings& settings) noexcept;

// FOneEuroQuatFilter다.
struct UeOneEuroRotation {
    Quatd Update(const Quatd& target, double deltaTime, double cutoffFrequency,
                 double responsiveness, double velocityCutoffFrequency) noexcept;

    Quatd previous = Quatd::Identity();
    Quatd previousRaw = Quatd::Identity();
    Vec3d previousHalfVelocity = Vec3d::Zero();
    bool isFirstRun = true;
};

} // namespace rocks::retarget_test
