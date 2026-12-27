#pragma once

#include <WorldIntegration/Components/VisibilityBasedPoseTick.h>

namespace rocks {

// 스킨 메시의 Tick 한 번이 할 일이다(Docs/Design/AnimationComposition 8.4절의 표).
struct SkeletalMeshPoseTickPlan {
    bool advancesCompositions = true;
    bool advancesMainPlayback = true;
    bool evaluatesPose = true;
    // 컴포지션이 아닌 재생(단일 재생이나 그래프)을 멈추면서 진행 중인 구간 이벤트를 끝낸다.
    bool endsMainEvents = false;
};

// 보이는지와 option으로 할 일을 정한다. isPlaying은 Tick을 시작할 때 진행 중인 컴포지션이
// 있는지, isBlending은 재생이 끝난 뒤에도 관성 블렌드가 남아 있는지, hasRootMotion은 그 가운데 root
// motion이 있는 재생이 있는지, isAdvancing은 이번 Tick에 시간이 흐르는지다.
//
// 사용 예:
//   const SkeletalMeshPoseTickPlan plan =
//       PlanSkeletalMeshPoseTick(IsPoseVisible(), VisibilityBasedPoseTick(), isPlaying,
//                                isBlending, hasRootMotion, delta > 0.0);
//   if (plan.evaluatesPose) { EvaluateAnimationPose(); }
constexpr SkeletalMeshPoseTickPlan
PlanSkeletalMeshPoseTick(bool isVisible, VisibilityBasedPoseTick option, bool isPlaying,
                         bool isBlending, bool hasRootMotion, bool isAdvancing) noexcept {
    SkeletalMeshPoseTickPlan plan;
    if (isVisible) {
        return plan;
    }

    switch (option) {
    case VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones:
        break;
    case VisibilityBasedPoseTick::AlwaysTickPose:
        plan.evaluatesPose = false;
        break;
    case VisibilityBasedPoseTick::OnlyTickAnimationCompositionsAndRefreshBonesWhenPlaying:
        // 보통의 블렌드 아웃은 재생 중이다. 관성 블렌드도 같게 끝까지 본다.
        plan.advancesMainPlayback = isPlaying || isBlending;
        plan.evaluatesPose = isPlaying || isBlending;
        break;
    case VisibilityBasedPoseTick::OnlyTickAnimationCompositionsWhenNotRendered:
        plan.advancesMainPlayback = false;
        plan.evaluatesPose = false;
        plan.endsMainEvents = isPlaying && isAdvancing;
        break;
    case VisibilityBasedPoseTick::OnlyTickPoseWhenRendered:
        // 보이지 않아도 Actor는 움직여야 한다. 블렌드 아웃 중에도 진행해야 재생이 끝난다.
        plan.advancesCompositions = hasRootMotion;
        plan.advancesMainPlayback = hasRootMotion;
        plan.evaluatesPose = false;
        break;
    }

    return plan;
}

} // namespace rocks
