#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionBlendStep.h>
#include <AnimationRuntime/Composition/AnimationCompositionWeightSpan.h>
#include <Core/Containers/Span.h>

// 재생 가중의 계산이다(Docs/Design/AnimationComposition 5.4절). 할당하지 않고 여러 스레드가 동시에
// 불러도 된다.
namespace rocks {

class PoseSkeleton;

// 비율 alpha(0~1, 밖이면 자른다)를 easing 곡선으로 바꾼 비율(0~1)이다(UE
// FAlphaBlend::AlphaToBlendOption). Custom은 alpha를 customCurve의 첫 키부터 마지막 키까지에 맞춰
// 읽는다.
//
// 계약(ROCKS_ASSERT): alpha는 NaN이 아니다. Custom이면 customCurve에 키가 하나 이상 있다. 다른
// 곡선은 customCurve를 보지 않는다.
ROCKS_ANIMATIONRUNTIME_API float EvaluateBlendEasing(BlendEasing easing, float alpha,
                                                     const TangentCurve* customCurve) noexcept;

// 경과 시간 time(초)까지 지난 시간의 비율(0–1)이다. 곡선을 적용하기 전의 값이고, blendTime이 0이면
// 1이다.
ROCKS_ANIMATIONRUNTIME_API float
AnimationCompositionBlendAlpha(const AnimationCompositionWeightSpan& span, double time) noexcept;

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

// 본별 블렌드 프로필을 적용한 본마다의 재생 가중을 out에 쓴다(7.3절, UE
// UBlendProfile::CalculateBoneWeight). steps를 처음부터 차례로 진행한다. TimeFactor는 블렌드 시간에
// scale을 곱한 것처럼 앞서가고, WeightFactor는 재생 가중에 scale을 곱한다. 0이 되지 않게 1e-5보다
// 작은 값은 1e-5로 올린다. 어느 단계에서도 앞서가지 않은 본은 weight 그대로다.
//
// 인자: weight는 마지막 단계까지 진행한 재생 가중이다. steps의 프로필이 메시에 없으면 프로필이 없는
// 단계로 본다. out의 길이는 본 수다(ROCKS_ASSERT). bones의 칸만 쓴다.
//
// 사용 예:
//   EvaluateBoneBlendWeights(skeleton, playback.blendSteps, playback.weight, required.Evaluate(),
//                            weights);
ROCKS_ANIMATIONRUNTIME_API void
EvaluateBoneBlendWeights(const PoseSkeleton& skeleton, const AnimationCompositionBlendSteps& steps,
                         float weight, Span<const uint16> bones, Span<float> out) noexcept;

} // namespace rocks
