#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Vector2.h>

namespace rocks::nodegraph {

struct GraphDocumentLayout;

} // namespace rocks::nodegraph

namespace rocks::editor {

class GraphCanvas;

// 캔버스가 보는 자리의 가운데다(그래프 좌표).
ROCKS_GRAPHVIEW_API Vec2 GraphViewCenter(const GraphCanvas& canvas) noexcept;

// 포인터의 자리 없이 만드는 노드(목록의 더하기 단추, 복제)를 둘 자리다(Docs/Design/NodeGraph
// 11.4.21절 GD-V164). 보기 가운데부터 아래로, 다음에는 오른쪽 열로 가며 캔버스의 그래프에 있는 다른
// 노드와 겹치지 않는 자리를 찾는다. 보이는 자리가 꽉 찼으면 가운데에서 조금씩 비킨다. layout은
// 캔버스가 연 문서의 배치다. 아직 배치하지 않은 노드는 흔한 크기로 본다.
//
// 사용 예:
//   auto read = canvas.Model()->Read();
//   query.position = FindFreeNodeSpot(canvas, read.Value().Layout());
ROCKS_GRAPHVIEW_API Vec2 FindFreeNodeSpot(const GraphCanvas& canvas,
                                          const nodegraph::GraphDocumentLayout& layout) noexcept;

} // namespace rocks::editor
