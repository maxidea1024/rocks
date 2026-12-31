#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 노드 하나가 지금 도는가다(Docs/Design/NodeGraph 11.4.24절 GD-V178).
enum class GraphNodeActivityKind : uint8 {
    // 평소 모양이다. 도는지 모르거나 도는 것이 뜻이 없는 노드다.
    None,
    // 돌지 않는다. 노드가 흐리다.
    Idle,
    Running
};

} // namespace rocks::editor
