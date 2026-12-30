#pragma once

#include <AnimationRuntime/Attributes/AnimationAttributeSet.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>

// 속성 묶음의 섞기, 차이, 보간이다(Docs/Design/AnimationRuntime 10.3절).
//
// 공통 규칙: 두 묶음은 서로 다른 객체다(ROCKS_ASSERT). 할당에 실패하면 그 오류를 돌려주고 target은
// 바뀌지 않는다. 한쪽에만 있는 속성의 다른 쪽은 기본값으로 본다. 가중은 1e-5 이하면 0으로 본다.
namespace rocks {

// 두 pose를 섞는다. target의 가중은 1 − alpha, other의 가중은 alpha다. alpha는 0과 1 사이로
// 자른다. 셋을 넘게 섞을 때는 거푸 부르지 않고 AnimationAttributeBlender를 쓴다.
//
// 사용 예:
//   if (auto blended = BlendAnimationAttributes(result, other, 0.25f); !blended) {
//       return blended;
//   }
ROCKS_ANIMATIONRUNTIME_API Result<void> BlendAnimationAttributes(AnimationAttributeSet& target,
                                                                 const AnimationAttributeSet& other,
                                                                 float alpha) noexcept;

// target을 base와의 차이로 바꾼다. 글의 차이는 target의 글이다. 크기의 차이는 비율이라 변화가
// 없으면 1이다.
//
// base에 다시 더하면 처음의 target이 된다. 다만 base에만 있던 수는 사라지지 않고 기본값으로 남고,
// base에만 있던 글은 그대로 남는다. base의 크기가 0인 축과 int32의 범위를 넘는 차이는 돌아오지
// 않는다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
ConvertAnimationAttributesToAdditive(AnimationAttributeSet& target,
                                     const AnimationAttributeSet& base) noexcept;

// 가산 클립의 차이다. ConvertAnimationAttributesToAdditive와 같지만 base에만 있는 속성은 만들지
// 않는다. 할당하지 않는다.
ROCKS_ANIMATIONRUNTIME_API void
ConvertClipAnimationAttributesToAdditive(AnimationAttributeSet& target,
                                         const AnimationAttributeSet& base) noexcept;

// target에 차이 additive를 weight만큼 더한다. 글은 target에 없거나 weight가 0.5보다 크면
// additive의 것이다. weight가 1을 넘으면 이동과 크기는 더 나가고 회전은 차이만큼에서 멈춘다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
AccumulateAdditiveAnimationAttributes(AnimationAttributeSet& target,
                                      const AnimationAttributeSet& additive, float weight) noexcept;

// 본마다 다른 가중으로 더한다. weights는 메시의 본 번호로 찾는다.
// 계약: 모든 속성의 본 번호가 weights 안이다(ROCKS_ASSERT).
ROCKS_ANIMATIONRUNTIME_API Result<void>
AccumulateAdditiveAnimationAttributesByBone(AnimationAttributeSet& target,
                                            const AnimationAttributeSet& additive,
                                            Span<const float> weights) noexcept;

// 갱신을 건너뛴 프레임에서 target을 goal 쪽으로 alpha만큼 옮긴다. 섞는 방식은 보지 않는다. 정수와
// 글은 alpha가 0.5를 넘으면 goal의 값이 된다. 글은 그때 goal에 없으면 지우고, 넘기 전에는
// goal에만 있어도 만들지 않는다. alpha가 1이면 goal과 같아진다.
ROCKS_ANIMATIONRUNTIME_API Result<void>
InterpolateAnimationAttributes(AnimationAttributeSet& target, const AnimationAttributeSet& goal,
                               float alpha) noexcept;

} // namespace rocks
