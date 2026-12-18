#pragma once

#include <Core/Math/Color.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::editor {

// 핀 타입 하나의 색이다(Docs/Design/NodeGraph 11.4.2절 개정 37 —
// GraphDomainVisuals::wireTypeColors). 고정 색 연결선 방식에서 출력 핀 타입이 type이면 그 연결선을
// color로 그린다(UE 머티리얼 Substrate 연결선 — MaterialGraphConnectionDrawingPolicy.cpp
// 130–133행).
//
// 사용 예:
//   const GraphPinTypeColor wireColors[] = {{surfaceType, substrateColor}};
//   visuals.wireTypeColors = wireColors;
struct GraphPinTypeColor {
    nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
    LinearColor color{};
};

} // namespace rocks::editor
