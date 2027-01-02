#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphCommand.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>

// 접기·펼치기 명령 목록 도우미다(Docs/Design/NodeGraph 10.1절 NG3c, 11.4.27절). 공통 명령만
// 만든다(실행은 GraphMutator::Execute — 실패하면 목록 전체가 되돌아간다).
//
// 사용 예:
//   GraphCommandList list(allocator);
//   auto built = BuildCollapseCommands(mutator.View(), &layout, mainGraph, selected, ids, list,
//                                      {.comments = selectedComments, .gridSize = 16.0f});
//   if (built) {
//       auto patch = mutator.Execute(source, mutator.Revision(), list);
//   }
//
// 한계: 순번 있는 출력 핀을 건너는 간선은 다시 이을 때 끝에 붙는다.

namespace rocks::nodegraph {

// 접은 그래프의 입력 노드를 옮긴 것들의 왼쪽 끝에서, 출력 노드를 오른쪽 끝에서 띄우는 가로
// 거리(캔버스 단위)다(UE CollapseNodesIntoGraph).
inline constexpr float FoldInputOffset = 160.0f;
inline constexpr float FoldOutputOffset = 300.0f;

// 새로 접은 그래프의 이름이다(문서에 저장하는 글 — UE UMaterialExpressionComposite).
inline constexpr StringView FoldedGraphTitle = "Collapsed Nodes";

// 접기에서 고르는 것이다.
struct GraphCollapseOptions {
    // 함께 옮길 주석이다. 그 그래프의 배치에 없는 id는 NotFound다.
    Span<const Guid> comments{};
    // 새 노드의 자리를 맞추는 격자다. 0이면 맞추지 않는다.
    float gridSize = 0.0f;
};

// 접으며 만든 것이다.
struct GraphCollapseResult {
    // 접은 그래프와 그것을 가진 Graph.Collapsed 노드다.
    Guid graph;
    Guid node;
};

// 펼치기 결과다. droppedDefaults는 Graph.Collapsed 입력 기본값 중 안쪽 받는 핀이 Hidden이거나
// 핀을 셀 수 없어 옮기지 못한 수다(진단용).
struct GraphFoldReport {
    uint32 droppedDefaults = 0;
};

// graph의 node를 접을 수 있는지다. 경계 노드, 지울 수 없는 노드(결과 노드), 등록되지 않은 종류,
// 도메인이 뺀 종류(GraphSchema::CanCollapseNode)는 접지 않는다. graph가 접힌 노드를 받지 않아도
// 거짓이다.
ROCKS_NODEGRAPH_API bool CanCollapseGraphNode(const GraphReadView& view, const Graph& graph,
                                              const GraphNode& node) noexcept;

// graph의 nodes와 options.comments를 새 Collapsed 하위 그래프로 접는 목록을 out 끝에 더한다.
// 경계를 건너는 간선이 닿는 안쪽 핀마다 경계 핀 하나를 만든다. 경계 핀의 차례는 nodes의 차례, 그
// 안에서 핀의 차례다. 키는 안쪽 핀의 이름이고, 겹치면 "_1"부터 붙인다(UE CreateUniquePinName).
// 새 id(하위 그래프·Graph.Collapsed·경계 노드 둘)는 ids에서 받는다. 접힌 노드는 옮긴 것들의 위치
// 평균에 온다. layout은 배치 위치 계산용이다(nullptr이면 원점).
// 오류: 그래프·노드·주석 없음 NotFound, nodes와 주석이 모두 비었거나 같은 id 두 번·경계 노드 포함
// InvalidArgument, 핀을 셀 수 없는 노드(자리 노드·migration 전)·고아 핀·구조(Structural) 핀에
// 건너는 간선이 닿거나 도메인 schema가 graph에 접힌 노드를 두지 못하게 하면(CanPlaceNode)
// Unsupported, 할당·발급 오류.
ROCKS_NODEGRAPH_API Result<void>
BuildCollapseCommands(const GraphReadView& view, const GraphDocumentLayout* layout, Guid graph,
                      Span<const Guid> nodes, GraphIdSource& ids, GraphCommandList& out,
                      const GraphCollapseOptions& options = {},
                      GraphCollapseResult* result = nullptr) noexcept;

// 펼치기에서 고르는 것이다.
struct GraphExpandOptions {
    // 배치다. 있으면 안의 노드와 주석을 서로의 자리를 지킨 채 위치 평균이 접힌 노드의 자리에 오게
    // 옮기고(UE MoveNodesToAveragePos), 주석도 함께 옮긴다. nullptr이면 노드의 좌표를 그대로 두고
    // 주석은 하위 그래프와 함께 사라진다.
    const GraphDocumentLayout* layout = nullptr;
    // 옮긴 자리를 맞추는 격자다. 0이면 맞추지 않는다.
    float gridSize = 0.0f;
};

// graph의 Graph.Collapsed collapsedNode를 펼치는 목록을 out 끝에 더한다. 하위 그래프의 경계 노드가
// 아닌 노드를 graph로 옮기고, 경계 핀마다 바깥 끝 × 안쪽 끝을 다시 잇는다(requireMake). 바깥 간선이
// 없던 Collapsed 입력의 기본값은 안쪽 받는 핀에 옮긴다(옮길 곳이 없으면 report에 센다). 오류: 노드
// 없음·Collapsed 아님·하위 그래프 없음 NotFound, Graph.Collapsed·경계 노드에 고아 핀이 있음
// Unsupported(그 간선·값을 이을 곳이 없다), 할당 오류.
ROCKS_NODEGRAPH_API Result<void>
BuildExpandCommands(const GraphReadView& view, Guid graph, Guid collapsedNode,
                    GraphCommandList& out, GraphFoldReport* report = nullptr,
                    const GraphExpandOptions& options = {}) noexcept;

} // namespace rocks::nodegraph
