#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Optional.h>

namespace rocks::nodegraph {

struct GraphFragment;
class NodeTypeRegistry;

// 조각의 노드와 주석이 놓인 자리다. 붙일 때의 기준점이다.
struct GraphFragmentPlacement {
    // 노드와 주석의 왼쪽 위다. BuildPasteCommands가 이 점을 GraphPasteOptions::position으로 옮긴다.
    Vec2 topLeft;
    // 노드 위치의 평균이다. 셀 노드가 없으면 주석의 평균이다.
    Vec2 center;
};

// fragment의 자리를 잰다. 하위 그래프 안은 보지 않는다. 비었으면 값이 없다.
//
// 양 끝이 있어야 하는 노드(NodeCapabilities::RequiresBothEnds)는 세지 않는다. 화면은 그런 노드를 두
// 끝 사이에 놓으므로 적힌 자리가 옛것일 수 있다(Docs/Design/NodeGraph 11.4.23절 GD-V169). 조각에
// 그런 노드뿐이면 센다.
//
// 사용 예(조각의 가운데를 point에 붙인다):
//   if (const auto placement = MeasureGraphFragment(fragment, registry)) {
//       options.position = point + (placement->topLeft - placement->center);
//   }
ROCKS_NODEGRAPHTOOLS_API Optional<GraphFragmentPlacement>
MeasureGraphFragment(const GraphFragment& fragment, const NodeTypeRegistry& registry) noexcept;

} // namespace rocks::nodegraph
