#pragma once

#include <Base/Guid.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>

namespace rocks::nodegraph {

class GraphCommandList;
class GraphReadView;
struct Graph;
struct GraphEdge;

} // namespace rocks::nodegraph

namespace rocks::editor {

// node의 key가 종류에서 사라졌지만 연결이나 값 때문에 남은 핀인지다. 마지막 연결을 끊으면 핀도
// 사라진다.
bool IsRetainedMaterialPin(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                           Guid node, Name key) noexcept;

// edge를 moved로 옮기는 명령을 더한다. 그대로인 끝이 사라진 핀이면 먼저 잇고 끊어 그 핀을 지키고,
// 아니면 먼저 끊는다(입력 핀은 연결을 하나만 받는다). moved의 새 끝은 이 명령보다 앞에서 그래프에
// 있어야 한다. 오류: 할당 실패.
//
// 사용 예:
//   nodegraph::GraphEdge moved = edge;
//   moved.toNode = replacement.id;
//   MoveMaterialEdge(context.view, graph, edge, moved, commands);
Result<void> MoveMaterialEdge(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                              const nodegraph::GraphEdge& edge, const nodegraph::GraphEdge& moved,
                              nodegraph::GraphCommandList& commands) noexcept;

} // namespace rocks::editor
