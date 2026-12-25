#pragma once

#include <Core/Text/Name.h>

namespace rocks {

// 상태 기계의 지금 상태가 바뀐 일 하나다(Docs/Design/AnimationGraph 16.10절).
struct AnimationStateChange {
    Name machine;
    // 처음 들어간 상태이거나, 다시 살아나 입구로 돌아갔거나, 분기점에서 나왔으면 비어 있다.
    Name previous;
    Name next;
};

} // namespace rocks
