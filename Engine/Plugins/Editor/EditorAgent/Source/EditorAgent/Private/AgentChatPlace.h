#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 사용자가 대화에서 보던 자리다. 글이 더 와도 같은 항목을 가리킨다.
struct AgentChatPlace {
    // 화면에 만든 첫 항목이다.
    uint64 from = 0;
    // 보이는 영역의 위 끝에 걸린 항목이다. isTurn이면 차례의 번호다.
    uint64 entry = 0;
    // 그 항목의 위 끝에서 보이는 영역의 위 끝까지다.
    float offset = 0;
    bool isTurn = false;
};

} // namespace rocks::editor
