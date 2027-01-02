#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphReadView.h>

// 화면에 보일 노드와 그래프의 이름이다(Docs/Design/NodeGraph 11.4.20절 GD-V156). 경로 표시, 지나온
// 길과 하위 그래프 목록이 같은 이름을 쓴다.
namespace rocks::nodegraph {

struct Graph;
struct GraphDocumentLayout;
struct GraphNode;

} // namespace rocks::nodegraph

namespace rocks::editor {

class GraphPinPresenter;

// node의 제목 첫 줄을 out에 쓴다(먼저 비운다). 화면의 노드 제목과 같다. presenter는 캔버스의
// 것이고 없어도 된다(GraphCanvas::PinPresenter). 오류: ReadGraphNodeTitle과 AdjustTitle의 오류.
ROCKS_GRAPHVIEW_API Result<void> ReadGraphNodeDisplayName(const nodegraph::GraphReadView& view,
                                                          const nodegraph::GraphNode& node,
                                                          const GraphPinPresenter* presenter,
                                                          Allocator& allocator,
                                                          String& out) noexcept;

// 접힌 노드(Graph.Collapsed)가 가진 그래프의 이름이다. 화면은 이것을 그 노드의 제목으로 쓰고,
// 제목을 고치면 이 이름이 바뀐다. 접힌 노드가 아니거나 이름이 없으면 비었다. 돌려준 글은 layout이
// 살아 있고 바뀌지 않는 동안만 쓴다.
//
// 사용 예:
//   const StringView title = ReadCollapsedGraphTitle(view, layout, node);
//   if (!title.IsEmpty()) { ... 노드의 제목으로 쓴다 ... }
ROCKS_GRAPHVIEW_API StringView ReadCollapsedGraphTitle(const nodegraph::GraphReadView& view,
                                                       const nodegraph::GraphDocumentLayout& layout,
                                                       const nodegraph::GraphNode& node) noexcept;

// node가 가진 접은 그래프다(없으면 null).
ROCKS_GRAPHVIEW_API const nodegraph::Graph*
FindCollapsedGraph(const nodegraph::GraphReadView& view, const nodegraph::GraphNode& node) noexcept;

// 하위 그래프의 이름을 out에 쓴다(먼저 비운다). 사람이 붙인 이름이 있으면 그것이고, 없거나 노드와
// 함께 만들 때의 이름(OwnedGraphRole::title) 그대로면 주인 노드의 제목이다. 주인이 하위 그래프를
// 여럿 가질 수 있으면 "Idle to Run (Condition)"처럼 역할을 붙인다. 주인이 없는 그래프(주 그래프)면
// 비운다. 부르는 쪽이 문서의 이름을 쓴다. 오류: 할당 실패, 제목 읽기 오류.
//
// 사용 예:
//   String name(allocator);
//   if (auto read = ReadGraphDisplayName(view, layout, graph, presenter, allocator, name); !read) {
//       return read;
//   }
ROCKS_GRAPHVIEW_API Result<void> ReadGraphDisplayName(const nodegraph::GraphReadView& view,
                                                      const nodegraph::GraphDocumentLayout& layout,
                                                      const nodegraph::Graph& graph,
                                                      const GraphPinPresenter* presenter,
                                                      Allocator& allocator, String& out) noexcept;

} // namespace rocks::editor
