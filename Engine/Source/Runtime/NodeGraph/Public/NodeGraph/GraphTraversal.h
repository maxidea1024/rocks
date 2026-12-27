#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeDescriptor.h>

// 그래프 연결 순회다(Docs/Design/NodeGraph 11.4.7절 NG5e2b — UE SGraphEditorImpl
// SelectAllInputNodes· SelectAllOutputNodes와 NG6 Select Upstream/Downstream이 같이 쓴다).
namespace rocks::nodegraph {

// graph에서 from 노드로부터 간선 한 걸음으로 닿는 노드를 out에 너비 우선 순서로 한 번씩 담는다.
// direction이 Input이면 입력 쪽(간선의 fromNode — 위쪽), Output이면 출력 쪽(toNode — 아래쪽)으로
// 간다. transitive면 닿은 노드에서 같은 방향으로 끝까지 간다(순환은 한 번만). from 노드는 간선으로
// 닿을 때만 담는다(순환으로 자신에게 돌아오거나 다른 from 노드에서 닿을 때 — 출발점이라는
// 것만으로는 담지 않는다). graph에 없는 from id와 끝이 없는 간선은 건너뛴다. 인접 표를 한 번 만들어
// O(노드 + 간선)이다.
//
// 사용 예(핀 메뉴 "Select All Input Nodes" — 상대 노드들에서 위쪽 끝까지):
//   Array<Guid> upstream(allocator);
//   if (auto walked = CollectConnectedNodes(graph, linked.View(), PinDirection::Input, true,
//                                           allocator, upstream); !walked) { return walked; }
//
// 인자: allocator는 임시 표와 out의 할당이다(out은 먼저 비운다). stops는 닿으면 담지만 거기서 더
// 나아가지 않는 노드다(from에 있어도 나아가지 않는다 — 머티리얼의 결과 노드처럼 모든 가지가 만나는
// 곳). 오류: 할당 실패(out은 비워진 채일 수 있다).
ROCKS_NODEGRAPH_API Result<void> CollectConnectedNodes(const Graph& graph, Span<const Guid> from,
                                                       PinDirection direction, bool transitive,
                                                       Allocator& allocator, Array<Guid>& out,
                                                       Span<const Guid> stops = {}) noexcept;

} // namespace rocks::nodegraph
