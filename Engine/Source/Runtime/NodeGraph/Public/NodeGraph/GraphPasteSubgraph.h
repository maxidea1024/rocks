#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::nodegraph {

// 붙인 노드와 함께 붙는 하위 그래프다. id는 모두 새 것이다. 붙이기 전의 문서에는 없다.
struct GraphPasteSubgraph {
    Guid graph;
    GraphRole role = GraphRole::Collapsed;
    uint32 domainRole = 0;
    // 이 그래프를 가진 노드와, 그 노드가 놓이는 그래프다.
    Guid ownerNode;
    Guid ownerGraph;
};

} // namespace rocks::nodegraph
