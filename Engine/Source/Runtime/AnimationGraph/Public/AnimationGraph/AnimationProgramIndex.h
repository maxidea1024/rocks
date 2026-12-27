#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>

// 프로그램의 번호가 없다는 뜻인 값이다(Docs/Design/AnimationGraph 17.5절).
namespace rocks {

// 상태 기계의 번호가 없다.
inline constexpr uint32 NoAnimationMachine = NumericLimits<uint32>::Max();

// 전이의 번호가 없다.
inline constexpr uint32 NoAnimationTransition = NumericLimits<uint32>::Max();

// pose 입력의 번호가 없다.
inline constexpr uint32 NoAnimationInput = NumericLimits<uint32>::Max();

// 그래프의 경계에 있는 노드가 아니다(AnimationPoseNode::boundary).
inline constexpr uint32 NoAnimationBoundary = NumericLimits<uint32>::Max();

// 블렌드의 표본이 아니라 그래프가 바로 재생하는 클립이다(AnimationSyncClip::blend).
inline constexpr uint32 NoAnimationSyncBlend = NumericLimits<uint32>::Max();

} // namespace rocks
