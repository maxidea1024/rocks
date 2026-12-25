#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 상태 기계의 전이가 두 상태를 잇는 방법이다(Docs/Design/AnimationGraph 6.4절, UE
// ETransitionLogicType). 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationTransitionMode : uint8 {
    // 두 상태를 함께 재생하며 섞는다.
    Standard = 0,
    // 바로 바꾸고, 뿌리 쪽의 관성 노드나 컴포넌트가 자세의 차이를 줄인다. 앞의 상태는 멈춘다.
    Inertial = 1,
    // 전이가 가진 그래프가 두 상태의 자세로 결과를 만든다.
    Custom = 2
};

inline constexpr uint32 AnimationTransitionModeCount = 3;

} // namespace rocks
