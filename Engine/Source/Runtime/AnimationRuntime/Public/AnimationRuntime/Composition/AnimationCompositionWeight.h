#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionWeightSpan.h>

// 재생 가중의 계산이다(Docs/Design/AnimationComposition 5.4절). 할당하지 않고 여러 스레드가 동시에
// 불러도 된다.
namespace rocks {

// 비율 alpha(0~1, 밖이면 자른다)를 easing 곡선으로 바꾼 비율(0~1)이다(UE
// FAlphaBlend::AlphaToBlendOption). Custom은 alpha를 customCurve의 첫 키부터 마지막 키까지에 맞춰
// 읽는다.
//
// 계약(ROCKS_ASSERT): alpha는 NaN이 아니다. Custom이면 customCurve에 키가 하나 이상 있다. 다른
// 곡선은 customCurve를 보지 않는다.
ROCKS_ANIMATIONRUNTIME_API float EvaluateBlendEasing(BlendEasing easing, float alpha,
                                                     const TangentCurve* customCurve) noexcept;

// 경과 시간 time(초)의 재생 가중이다. startTime 전이면 시작한 순간의 값이다.
//
// 사용 예(블렌드 인 중 정지: 그 순간의 가중에서 0으로):
//   AnimationCompositionWeightSpan stop;
//   stop.startTime = now;
//   stop.from = EvaluateAnimationCompositionWeight(blendIn, now);
//   stop.to = 0.0f;
//   stop.blendTime = blendOut.time;
ROCKS_ANIMATIONRUNTIME_API float
EvaluateAnimationCompositionWeight(const AnimationCompositionWeightSpan& span,
                                   double time) noexcept;

} // namespace rocks
