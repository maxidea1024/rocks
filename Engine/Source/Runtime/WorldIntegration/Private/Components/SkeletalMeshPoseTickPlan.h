#pragma once

#include <WorldIntegration/Components/VisibilityBasedPoseTick.h>

namespace rocks {

// 스킨 메시의 Tick 한 번이 할 일이다(Docs/Design/AnimationComposition 8.4절의 표).
struct SkeletalMeshPoseTickPlan {
    bool advancesCompositions = true;
    bool advancesClip = true;
    bool evaluatesPose = true;
    // 단일 클립을 멈추면서 그 클립의 진행 중인 구간 이벤트를 끝낸다.
    bool endsClipEvents = false;
};

// 보이는지와 option으로 할 일을 정한다. isPlaying은 Tick을 시작할 때 진행 중인 컴포지션이
// 있는지, hasRootMotion은 그 가운데 root motion이 있는 재생이 있는지, isAdvancing은 이번
// Tick에 시간이 흐르는지다.
//
// 사용 예:
//   const SkeletalMeshPoseTickPlan plan =
//       PlanSkeletalMeshPoseTick(IsPoseVisible(), VisibilityBasedPoseTick(), isPlaying,
//                                hasRootMotion, delta > 0.0);
//   if (plan.evaluatesPose) { EvaluateAnimationPose(); }
constexpr SkeletalMeshPoseTickPlan PlanSkeletalMeshPoseTick(bool isVisible,
                                                            VisibilityBasedPoseTick option,
                                                            bool isPlaying, bool hasRootMotion,
                                                            bool isAdvancing) noexcept {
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
        plan.advancesClip = isPlaying;
        plan.evaluatesPose = isPlaying;
        break;
    case VisibilityBasedPoseTick::OnlyTickAnimationCompositionsWhenNotRendered:
        plan.advancesClip = false;
        plan.evaluatesPose = false;
        plan.endsClipEvents = isPlaying && isAdvancing;
        break;
    case VisibilityBasedPoseTick::OnlyTickPoseWhenRendered:
        // 보이지 않아도 Actor는 움직여야 한다. 블렌드 아웃 중에도 진행해야 재생이 끝난다.
        plan.advancesCompositions = hasRootMotion;
        plan.advancesClip = hasRootMotion;
        plan.evaluatesPose = false;
        break;
    }

    return plan;
}

} // namespace rocks
