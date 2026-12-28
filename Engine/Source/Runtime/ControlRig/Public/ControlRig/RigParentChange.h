#pragma once

#include <Base/Types.h>

namespace rocks {

// 부모나 그 가중을 바꿀 때 요소의 무엇을 지킬지다.
enum class RigParentChange : uint8 {
    // 자리를 지킨다. 손에 든 칼을 놓을 때 쓴다.
    KeepGlobal,
    // 부모 기준의 값을 지킨다. 새 부모에 같은 모양으로 붙는다.
    KeepLocal
};

} // namespace rocks
