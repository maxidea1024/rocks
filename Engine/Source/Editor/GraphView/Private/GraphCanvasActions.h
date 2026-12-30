#pragma once

#include <GraphView/GraphHit.h>
#include <NodeGraphTools/GraphActions.h>

namespace rocks::editor {

// 캔버스의 핀을 노드 만들기 문맥(GraphMenuQuery::fromPins)의 핀으로 바꾼다.
inline nodegraph::GraphMenuPin ToGraphMenuPin(const GraphPinRef& pin) noexcept {
    return {nodegraph::PinRef{pin.node, pin.pin}, pin.direction};
}

} // namespace rocks::editor
