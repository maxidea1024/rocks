#pragma once

#include <AnimationRuntime/Attributes/AnimationAttributeValue.h>

// 속성 값 하나의 차이와 보간이다(Docs/Design/AnimationRuntime 10.3절). 두 값의 타입은 같다.
namespace rocks::animation_runtime_detail {

// double을 가까운 int32로 바꾼다. 범위를 넘으면 끝 값이다.
int32 RoundToAnimationAttributeInt(double value) noexcept;

// value − base다. 회전은 value · base⁻¹, 크기는 비율이다. 글은 value다.
AnimationAttributeValue SubtractAnimationAttribute(const AnimationAttributeValue& value,
                                                   const AnimationAttributeValue& base) noexcept;

// value에 차이 delta를 weight만큼 더한 값이다. 글은 weight가 0.5보다 크면 delta다.
AnimationAttributeValue AddAnimationAttribute(const AnimationAttributeValue& value,
                                              const AnimationAttributeValue& delta,
                                              float weight) noexcept;

// from에서 to로 alpha만큼 옮긴 값이다. 정수와 글은 alpha가 0.5를 넘으면 to다.
AnimationAttributeValue InterpolateAnimationAttribute(const AnimationAttributeValue& from,
                                                      const AnimationAttributeValue& to,
                                                      float alpha) noexcept;

} // namespace rocks::animation_runtime_detail
