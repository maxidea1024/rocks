#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 전이 요청을 몇 번 쓸 수 있는지다(Docs/Design/AnimationGraph 6.6절, UE
// ETransitionRequestQueueMode). 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationTransitionQueue : uint8 {
    // 한 전이가 쓰면 사라진다.
    Shared = 0,
    // 전이마다 한 번씩 쓴다. 유지 시간이 끝날 때까지 남는다.
    Unique = 1
};

} // namespace rocks
