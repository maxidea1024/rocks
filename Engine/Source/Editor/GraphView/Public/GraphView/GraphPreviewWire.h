#pragma once

#include <Core/Math/Vector2.h>
#include <GraphView/GraphWireLook.h>

namespace rocks::editor {

// 연결 drag의 미리보기 선 하나다(Docs/Design/NodeGraph 11.4절 NG5d GD-V27 — UE
// DrawPreviewConnector). 시작·끝은 패널 좌표이고 늘 출력 → 입력 방향이다: 출력 핀에서 끌면 핀 →
// 커서, 입력 핀에서 끌면 커서 → 핀. 모양은 시작 핀의 연결선 모양이다.
//
// 사용 예:
//   const GraphPreviewWire wire{pinPoint, cursor, look};
//   (void)wireLayer->SetPreviewWires(Span<const GraphPreviewWire>(&wire, 1));
struct GraphPreviewWire {
    Vec2 start{};
    Vec2 end{};
    GraphWireLook look;
};

} // namespace rocks::editor
