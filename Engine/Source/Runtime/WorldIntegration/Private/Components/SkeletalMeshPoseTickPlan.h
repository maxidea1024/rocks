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
// 있는지, isAdvancing은 이번 Tick에 시간이 흐르는지다.
//
// 사용 예:
//   const SkeletalMeshPoseTickPlan plan =
//       PlanSkeletalMeshPoseTick(IsPoseVisible(), VisibilityBasedPoseTick(), isPlaying,
//                                delta > 0.0);
//   if (plan.evaluatesPose) { EvaluateAnimationPose(); }
constexpr SkeletalMeshPoseTickPlan PlanSkeletalMeshPoseTick(bool isVisible,
                                                            VisibilityBasedPoseTick option,
                                                            bool isPlaying,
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
        plan.advancesCompositions = false;
        plan.advancesClip = false;
        plan.evaluatesPose = false;
        break;
    }

    return plan;
}

} // namespace rocks
