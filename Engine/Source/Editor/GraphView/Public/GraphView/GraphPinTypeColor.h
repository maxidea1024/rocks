#pragma once

#include <Core/Math/Color.h>
#include <NodeGraph/NodeTypeDescriptor.h>

namespace rocks::editor {

// 핀 타입 하나의 색이다(Docs/Design/NodeGraph 11.4.2절 개정 37·38 —
// GraphDomainVisuals::wireTypeColors·unconnectedPinTypeColors). 고정 색 연결선 방식에서 한쪽 끝 핀
// 타입이 type이면 그 연결선을 color로 그린다(UE 머티리얼 Substrate 연결선 —
// MaterialGraphConnectionDrawingPolicy.cpp 130행). 연결되지 않은 핀 색 테이블에서는 type 핀이
// 연결되지 않았을 때 color다(UE FSubstrateWidget::GetPinColor 마지막 규칙).
//
// 사용 예:
//   const GraphPinTypeColor wireColors[] = {{surfaceType, substrateColor}};
//   visuals.wireTypeColors = wireColors;
struct GraphPinTypeColor {
    nodegraph::PinTypeId type = nodegraph::UnresolvedPinType;
    LinearColor color{};
};

} // namespace rocks::editor
