#pragma once

#include <Base/Guid.h>

namespace rocks::editor {

// 그래프 문서 안 노드 하나의 자리다. 노드 id는 문서에서 겹치지 않지만, 그래프를 함께 두면 문서를 다
// 훑지 않고 찾는다.
struct GraphNodePlace {
    Guid graph;
    Guid node;

    bool operator==(const GraphNodePlace&) const noexcept = default;
};

} // namespace rocks::editor
