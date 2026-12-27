#pragma once

#include <Animation/Blend/AnimationBlendAxis.h>
#include <Animation/Blend/AnimationBlendRateAxis.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// 재생 속도에 곱하는 값의 크기 상한이다(Docs/Design/AnimationBlend 5.3절).
inline constexpr double AnimationBlendMaxRateScale = 10.0;

// 입력을 따라가도록 재생 속도에 곱할 값이다(UE UBlendSpace::ComputeAxisScaleFactor —
// Docs/Design/AnimationBlend 5.3절). 완화한 입력이 실제 입력보다 뒤처진 만큼, 그리고 축 범위를 넘은
// 만큼 재생을 빠르거나 느리게 해 발이 미끄러지지 않게 한다. 두 값의 부호가 다르면 음수다.
//
// 인자: input은 실제 입력, smoothed는 AnimationBlendInputSmoother::Advance의 결과다.
// 결과: ±AnimationBlendMaxRateScale 안의 유한한 값이다. rateAxis가 None이면 1이다.
// 계약: axes와 rateAxis는 검증을 통과한 값이고 두 입력은 유한하다.
ROCKS_ANIMATIONRUNTIME_API double AnimationBlendRateScale(Span<const AnimationBlendAxis> axes,
                                                          AnimationBlendRateAxis rateAxis,
                                                          Vec2d input, Vec2d smoothed) noexcept;

} // namespace rocks
