#pragma once

#include <AnimationGraph/AnimationTransitionOverwrite.h>
#include <AnimationGraph/AnimationTransitionQueue.h>
#include <Core/Math/MathUtility.h>
#include <Meta/Annotations.h>

namespace rocks {

// 전이 요청의 설정이다(Docs/Design/AnimationGraph 6.6절, UE RequestTransitionEvent의 인자).
//
// 사용 예:
//   AnimationTransitionRequestOptions options;
//   options.lifetime = 0.35f;                                   // 버튼을 조금 일찍 눌러도 받는다
//   options.overwrite = AnimationTransitionOverwrite::Overwrite; // 마지막에 누른 것만 남긴다
//   (void)mesh.RequestAnimationTransition(dodgeName, options);
ROCKS_STRUCT()
struct AnimationTransitionRequestOptions {
    ROCKS_GENERATED_BODY()

    // 어떤 전이도 쓰지 않은 요청이 남아 있는 월드 시간(초)이다. 0보다 커야 한다.
    ROCKS_PROPERTY(Edit, Category = "Transition Request") float lifetime = 0.2f;
    ROCKS_PROPERTY(Edit, Category = "Transition Request")
    AnimationTransitionQueue queue = AnimationTransitionQueue::Shared;
    ROCKS_PROPERTY(Edit, Category = "Transition Request")
    AnimationTransitionOverwrite overwrite = AnimationTransitionOverwrite::Append;

    // 요청에 쓸 수 있는 값인지다.
    bool IsValid() const noexcept {
        return math::IsFinite(lifetime) && lifetime > 0.0f;
    }
};

} // namespace rocks
