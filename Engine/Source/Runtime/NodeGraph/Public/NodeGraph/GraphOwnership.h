#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>

// 노드가 가진 하위 그래프를 찾고 만드는 함수다(Docs/Design/NodeGraph 10.2절). 그래프의 ownerNode가
// 주인 노드를 가리킨다. 문서가 정규 순서여야 한다(6.3절). 스레드: 문서 소유 lane.
namespace rocks::nodegraph {

class NodeTypeRegistry;
struct NodeTypeDescriptor;

// node가 가진 domainRole 그래프다(역할 DomainDefined). 없으면 nullptr이다. 포인터는 문서의 그래프
// 목록이 바뀔 때까지 유효하다.
//
// 사용 예(전이의 조건 그래프):
//   const Graph* condition = FindOwnedGraph(document, transition.id, ConditionRole);
ROCKS_NODEGRAPH_API const Graph* FindOwnedGraph(const GraphDocument& document, Guid node,
                                                uint32 domainRole) noexcept;

// graph의 주인 노드가 있는 그래프다. 주인이 없거나 문서에 없으면 nullptr이다.
ROCKS_NODEGRAPH_API const Graph* FindOwnerGraph(const GraphDocument& document,
                                                const Graph& graph) noexcept;

// graph의 노드가 놓인 자리를 정하는 그래프다: graph가 접힌 그래프면 주인을 따라 올라가 처음 만나는
// 접히지 않은 그래프, 아니면 graph다. 주인이 문서에 없으면 nullptr이다. GraphSchema::CanPlaceNode에
// 넘긴다.
ROCKS_NODEGRAPH_API const Graph* FindContextGraph(const GraphDocument& document,
                                                  const Graph& graph) noexcept;

// node의 종류가 createWithNode로 적은 하위 그래프마다 AddGraph와 기본 노드 명령(schema
// CreateDefaultNodes)을 out 끝에 더한다. node를 더하는 명령을 앞에 두고 부른다. 그런 하위 그래프가
// 없거나 등록되지 않은 종류면 아무것도 더하지 않는다.
//
// 사용 예:
//   list.AddNode(machineGraph, state, layout);
//   if (auto owned = AppendOwnedGraphs(view, state.type, state.id, ids, list); !owned) { ... }
//
// 오류: 기본 노드의 종류가 또 createWithNode 하위 그래프를 요구하면 Unsupported, schema·ids·out의
// 오류. 실패하면 out에 쓰다 만 명령이 남는다(부르는 쪽이 버린다).
ROCKS_NODEGRAPH_API Result<void> AppendOwnedGraphs(const GraphReadView& view, NodeTypeId type,
                                                   Guid node, GraphIdSource& ids,
                                                   GraphCommandList& out) noexcept;

// descriptor가 domainRole 하위 그래프를 적었는지다(NodeTypeDescriptor::ownedGraphs).
ROCKS_NODEGRAPH_API bool HasOwnedGraphRole(const NodeTypeDescriptor& descriptor,
                                           uint32 domainRole) noexcept;

// owner 노드가 graph의 주인이 될 수 있는 종류인지다(GI16·GI17): 접힌 그래프는 Graph.Collapsed,
// 도메인 그래프는 그 역할을 적은 종류다. 등록되지 않은 종류와 migration 전 노드는 도메인 그래프에
// 대해 늘 참이다. graph는 role과 domainRole만 본다.
ROCKS_NODEGRAPH_API bool CanOwnGraph(const NodeTypeRegistry& registry, DomainId domain,
                                     const GraphNode& owner, const Graph& graph) noexcept;

// 경계 목록(inputs 뒤에 outputs를 이은 것)의 position번째 핀이 GI15를 지키는지다: 키가 None이
// 아니고 앞의 핀과 겹치지 않으며, 타입 이름이 있고, 간선 상한이 1 이상이고, 종류가 Data나 Flow다.
// 목록 전체의 핀 수(MaxPinsPerNode)는 부르는 쪽이 본다.
ROCKS_NODEGRAPH_API bool IsValidBoundaryPin(Span<const GraphBoundaryPin> inputs,
                                            Span<const GraphBoundaryPin> outputs,
                                            usize position) noexcept;

} // namespace rocks::nodegraph
