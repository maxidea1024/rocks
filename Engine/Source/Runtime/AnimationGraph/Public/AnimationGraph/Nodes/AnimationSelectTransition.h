#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 고르기 노드가 새 입력으로 바꾸는 방법이다(Docs/Design/AnimationGraph 15.8절, UE
// EBlendListTransitionType). 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationSelectTransition : uint8 {
    // 두 입력을 함께 재생하며 섞는다.
    Blend = 0,
    // 바로 바꾸고, 뿌리 쪽의 관성 노드나 컴포넌트가 자세의 차이를 줄인다. 앞의 입력은 멈춘다.
    Inertial = 1
};

inline constexpr uint32 AnimationSelectTransitionCount = 2;

} // namespace rocks
