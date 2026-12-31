#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::nodegraph {

// 두 노드 사이에 놓이는 노드의 두 간선이다(상태 기계의 전이).
struct GraphLinkEnds {
    // 출발 노드에서 들어오는 간선이다.
    GraphEdge source;
    // 도착 노드로 나가는 간선이다.
    GraphEdge target;
};

// graph의 node가 두 노드를 잇는 화살표로 보이는지 보고, 그렇다면 두 간선을 out에 채운다
// (Docs/Design/NodeGraph 11.4.23절 GD-V169). 조건은 양 끝이 있어야 하는
// 종류(NodeCapabilities::RequiresBothEnds)이고, 들어오는 간선과 나가는 간선이 하나씩이며, 두 끝이
// 모두 그래프에 있고 같은 종류의 노드가 아닌 것이다. 그래프나 노드가 없으면 거짓이다.
//
// 오류: 할당 실패.
ROCKS_NODEGRAPHTOOLS_API Result<bool> FindGraphLinkEnds(const GraphReadView& view, Guid graph,
                                                        Guid node, Allocator& scratch,
                                                        GraphLinkEnds& out) noexcept;

} // namespace rocks::nodegraph
