#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <NodeGraph/GraphIdMapping.h>
#include <NodeGraph/GraphPasteSubgraph.h>

namespace rocks::nodegraph {

// 붙인 노드가 놓이는 자리다(Docs/Design/NodeGraph 11.4.23절 GD-V176).
// GraphSchema::AdjustPastedNodes를 부르는 동안만 유효하다.
struct GraphPasteContext {
    // 붙일 그래프다. 고른 노드가 여기에 놓인다.
    Guid graph;
    // 조각을 복사한 바로 그 문서의 그 그래프에 붙인다.
    bool isSourceGraph = false;
    // 노드마다 옛 id와 새 id다. 함께 붙는 하위 그래프 안의 노드도 든다.
    Span<const GraphIdMapping> ids;
    // ids[i]의 노드가 놓이는 그래프의 새 id다.
    Span<const Guid> nodeGraphs;
    // 함께 붙는 하위 그래프다.
    Span<const GraphPasteSubgraph> subgraphs;
};

} // namespace rocks::nodegraph
