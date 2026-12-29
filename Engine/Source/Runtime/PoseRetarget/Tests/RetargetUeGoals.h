#pragma once

#include "RetargetIkScene.h"

#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <PoseRetarget/BlendToSourceGoalStepSettings.h>
#include <PoseRetarget/ChainGoalSettings.h>
#include <PoseRetarget/OffsetGoalStepSettings.h>
#include <PoseRetarget/ScaleGoalStepSettings.h>
#include <PoseRetarget/WeaponGoalStepSettings.h>

// UE 5.8의 목표 op의 식을 옮긴 시험용 함수다(Docs/Design/PoseRetarget 5.6절). 우리 코드를 부르지
// 않는다.
namespace rocks::retarget_test {

// UE FIKRigGoal의 Position, Rotation이다. Rotator로 바꾸지 않고 쿼터니언으로 둔다.
struct UeGoal {
    Vec3d position = Vec3d::Zero();
    Quatd rotation;
};

// 한 사슬의 목표를 구할 때 보는 것이다. S는 원본, T는 대상, 0은 리타깃 pose다.
struct UeGoalInput {
    // limb의 값을 장면에서 모은다. scene.Run()을 부른 뒤여야 한다.
    UeGoalInput(IkScene& scene, const Limb& limb) noexcept;

    Transform3d sourceStart0;
    Transform3d sourceEnd0;
    Transform3d sourceStart;
    Transform3d sourceEnd;
    Transform3d targetStart0;
    Transform3d targetEnd0;
    Transform3d targetStart;
    Transform3d targetEnd;
    // UE PelvisTranslationDelta와 AffectIKWeight다.
    Vec3d pelvisDelta;
    Vec3d affectIk;
};

// FQuat::FastLerp와 GetNormalized다.
Quatd BlendGoalLikeUe(const Quatd& from, const Quatd& to, double alpha) noexcept;

// FIKChainRetargeter::GenerateGoalTransform.
UeGoal MakeChainGoalLikeUe(const UeGoalInput& input, const ChainGoalSettings& settings) noexcept;

// FIKChainToBlend::Run. 골반의 거리는 1.5절대로 IK가 따라가는 만큼 곱한다(UE와 같다).
void BlendGoalToSourceLikeUe(const UeGoalInput& input, double alpha,
                             const BlendToSourceGoalSettings& settings, UeGoal& goal) noexcept;

// FIKChainToOffset::Run.
void OffsetGoalLikeUe(const OffsetGoalStepSettings& whole, const OffsetGoalSettings& settings,
                      UeGoal& goal) noexcept;

// FIKChainToScale::Run.
void ScaleGoalLikeUe(const UeGoalInput& input, double alpha, const ScaleGoalSettings& settings,
                     UeGoal& goal) noexcept;

} // namespace rocks::retarget_test
