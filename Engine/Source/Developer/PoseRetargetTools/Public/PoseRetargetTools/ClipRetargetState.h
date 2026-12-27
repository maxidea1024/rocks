#pragma once

#include <Base/Types.h>

namespace rocks {

// 계획의 줄 하나가 어디까지 왔는지다(ClipRetargetItem::state).
enum class ClipRetargetState : uint8 {
    // 아직 만들지 않았다. issue가 있으면 실행해도 만들지 않는다.
    Planned,
    // 고르지 않은 기준 클립(isAdded)의 새 경로에 대상 뼈대의 클립이 이미 있다. 만들지 않고 그것을
    // 쓴다. target이 그 클립이다.
    Reused,
    Written,
    // 실행하면서 실패했다. 까닭은 issue에 있다.
    Failed,
    // 만들었다가 취소나 오류로 실행이 끝나 지웠다.
    Removed
};

} // namespace rocks
