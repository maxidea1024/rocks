#pragma once

#include <Base/Guid.h>
#include <Core/Math/Vector2.h>
#include <Core/Optional.h>
#include <GraphView/GraphHit.h>

namespace rocks::editor {

// 끌어 놓은 자리다(GraphDropHandler). 노드 몸통 위는 어느 처리기에도 주지 않는다.
struct GraphDropSpot {
    // 보고 있는 그래프다.
    Guid graph;
    // 포인터의 그래프 점이다(격자에 맞추지 않았다).
    Vec2 point;
    // 포인터 아래의 핀이다. 빈 곳이나 연결선 위면 없다.
    Optional<GraphPinRef> pin;
};

} // namespace rocks::editor
