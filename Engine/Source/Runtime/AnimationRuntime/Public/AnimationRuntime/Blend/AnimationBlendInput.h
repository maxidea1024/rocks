#pragma once

#include <Animation/Blend/AnimationBlendAxis.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>

namespace rocks {

// 입력을 축의 범위에 넣는다(UE GetClampedAndWrappedBlendInput — Docs/Design/AnimationBlend 4.1절).
// wrapInput인 축은 반대쪽에서 이어지게 감싸고, 아니면 가까운 끝으로 자른다. 범위 안의 값은 그대로다
// (감싸는 축에서도 max는 max로 남는다). 축이 하나면 y는 0이다.
//
// 계약: axes는 검증을 통과한 축 1개나 2개이고 input은 유한하다. 할당하지 않는다.
ROCKS_ANIMATIONRUNTIME_API Vec2d ClampAnimationBlendInput(Span<const AnimationBlendAxis> axes,
                                                          Vec2d input) noexcept;

// 범위 안의 입력을 축마다 0(min)에서 1(max)로 바꾼다. 축이 하나면 y는 0이다. 계약은 위와 같다.
ROCKS_ANIMATIONRUNTIME_API Vec2d NormalizeAnimationBlendInput(Span<const AnimationBlendAxis> axes,
                                                              Vec2d input) noexcept;

} // namespace rocks
