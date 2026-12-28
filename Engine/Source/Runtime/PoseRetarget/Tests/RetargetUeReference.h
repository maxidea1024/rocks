#pragma once

#include "RetargetTestScene.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <PoseRetarget/PelvisRetargetSettings.h>
#include <PoseRetarget/RetargetChainSettings.h>

// UE 5.8의 식을 옮긴 시험용 함수다(Docs/Design/PoseRetarget 5.6절). 우리 코드를 부르지 않는다.
namespace rocks::retarget_test {

// UE FIKRetargetPelvisMotionOp::RetargetPelvisTransform.
struct UePelvis {
    Quatd rotation = Quatd::Identity();
    Vec3d position = Vec3d::Zero();
    // UE PelvisTranslationDelta다.
    Vec3d correction = Vec3d::Zero();
};

UePelvis MovePelvisLikeUe(const PelvisRetargetSettings& settings,
                          const Transform3d& sourceReference, const Transform3d& targetReference,
                          const Transform3d& source) noexcept;

// 골반과 모든 사슬을 UE의 식으로 옮긴 대상의 component 변환이다. 사슬의 설정은 모두 같다. 원본과
// 대상의 기준 pose는 크기가 1이어야 한다.
//
// UE의 흠은 1.5절대로 고쳐 옮겼다: MatchScaledChain의 비율. 흠이 드러나는 나머지 방식은 다루지
// 않는다: 회전 None, 대상이 더 긴 OneToOneReversed, 위치 GloballyScaled·Absolute·OrientAndScale.
Array<Transform3d> RetargetLikeUe(RetargetScene& scene, const PelvisRetargetSettings& pelvis,
                                  const RetargetChainSettings& chains) noexcept;

} // namespace rocks::retarget_test
