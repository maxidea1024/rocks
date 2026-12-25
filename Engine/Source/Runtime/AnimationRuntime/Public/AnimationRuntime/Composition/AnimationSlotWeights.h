#pragma once

#include <AnimationRuntime/Composition/AnimationSlotPlayback.h>
#include <Core/Containers/Span.h>

namespace rocks {

// 슬롯 하나에서 재생들이 차지하는 비율이다(Docs/Design/AnimationComposition 7.1절). pose 평가와
// root motion이 같은 값을 쓴다.
//
// 사용 예:
//   const AnimationSlotWeights weights = ComputeAnimationSlotWeights(playbacks.View());
//   const float share = weights.Of(playbacks[0]);   // 바탕은 weights.source만큼 남는다
struct AnimationSlotWeights {
    // 합이 1을 넘지 않게 재생 가중을 나눌 값이다(1 이상).
    float divisor = 1.0f;
    // 재생이 덮고 남은 바탕의 가중(0–1)이다. 가산 재생은 바탕을 덮지 않는다.
    float source = 1.0f;

    // playback의 가중이다. 세그먼트가 없는 트랙은 슬롯을 쓰지 않으므로 0이다.
    ROCKS_ANIMATIONRUNTIME_API float Of(const AnimationSlotPlayback& playback) const noexcept;
    // 재생이 바탕을 모두 덮는지다. 그러면 EvaluateAnimationSlot이 바탕을 읽지 않는다.
    ROCKS_ANIMATIONRUNTIME_API bool CoversSource() const noexcept;
};

// playback의 트랙에 세그먼트가 있는지다. 없으면 슬롯을 쓰지 않는 것과 같다(UE
// UAnimMontage::IsValidSlot).
//
// 계약(ROCKS_ASSERT): composition이 있고 track이 그 트랙 수보다 작다.
ROCKS_ANIMATIONRUNTIME_API bool UsesAnimationSlot(const AnimationSlotPlayback& playback) noexcept;

// playbacks는 같은 슬롯을 쓰는 모든 재생이다. 할당하지 않는다.
//
// 계약(ROCKS_ASSERT): 가중은 0 이상이고 유한하다.
ROCKS_ANIMATIONRUNTIME_API AnimationSlotWeights
ComputeAnimationSlotWeights(Span<const AnimationSlotPlayback> playbacks) noexcept;

} // namespace rocks
