#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>

// 연결 끊기 명령을 만드는 함수다(Docs/Design/NodeGraph 10.2절). 양 끝이 있어야 하는
// 노드(NodeCapabilities::RequiresBothEnds — 상태 기계의 전이)는 한쪽 간선을 모두 잃으면 뜻이
// 없으므로 끊기와 함께 지운다. 명령 실행은 호출자가 한다.
namespace rocks::nodegraph {

// graph의 node에 들어오는 간선과 나가는 간선이 하나씩은 있는지다. 노드가 없으면 거짓이다.
ROCKS_NODEGRAPHTOOLS_API bool HasLinksAtBothEnds(const GraphReadView& view, Guid graph,
                                                 Guid node) noexcept;

// graph에서 edges(양 끝만 본다)를 끊으면 한쪽 간선을 모두 잃는 RequiresBothEnds 노드를 out에 id
// 순으로 채운다(먼저 비운다). 끊기 전부터 한쪽이 없던 노드는 넣지 않는다. 오류: 그래프가 없으면
// NotFound, 할당 실패.
ROCKS_NODEGRAPHTOOLS_API Result<void> CollectNodesLosingEnds(const GraphReadView& view, Guid graph,
                                                             Span<const GraphEdge> edges,
                                                             Array<Guid>& out) noexcept;

// graph에서 edges를 끊는 명령을 out 끝에 더한다: 간선마다 Disconnect 하나, 그 뒤에 끝을 잃는 노드를
// 지우는 RemoveNodes 하나(없으면 뺀다).
//
// 사용 예(핀의 연결 모두 끊기):
//   GraphCommandList list(allocator);
//   if (auto built = BuildBreakLinkCommands(view, graph, pinEdges, list); built) {
//       model.Execute(list, title);
//   }
//
// 오류: 그래프가 없으면 NotFound, 할당 실패. 실패하면 out에 쓰다 만 명령이 남는다.
ROCKS_NODEGRAPHTOOLS_API Result<void> BuildBreakLinkCommands(const GraphReadView& view, Guid graph,
                                                             Span<const GraphEdge> edges,
                                                             GraphCommandList& out) noexcept;

} // namespace rocks::nodegraph
