#pragma once

#include <Base/Types.h>

// 프로그램의 번호가 없다는 뜻인 값이다(Docs/Design/AnimationGraph 17.5절).
namespace rocks {

// 상태 기계의 번호가 없다.
inline constexpr uint32 NoAnimationMachine = 0xffffffffu;

// 전이의 번호가 없다.
inline constexpr uint32 NoAnimationTransition = 0xffffffffu;

// pose 입력의 번호가 없다.
inline constexpr uint32 NoAnimationInput = 0xffffffffu;

// 그래프의 경계에 있는 노드가 아니다(AnimationPoseNode::boundary).
inline constexpr uint32 NoAnimationBoundary = 0xffffffffu;

// 블렌드의 표본이 아니라 그래프가 바로 재생하는 클립이다(AnimationSyncClip::blend).
inline constexpr uint32 NoAnimationSyncBlend = 0xffffffffu;

} // namespace rocks
