#pragma once

#include "GraphGestureRules.h"

namespace rocks::editor {

// 핀·연결선 누름 수식키 규칙이다(Docs/Design/NodeGraph 11.4절 NG5d2 GD-V38·GD-V39 — UE
// SGraphPin::OnPinMouseDown 438–545행, SGraphPanel::OnMouseButtonDown 1039–1093행). 캔버스가 부르고
// 시험이 직접 확인한다.

// 핀 누름 종류다.
enum class GraphPinPress : uint8 {
    // 처리만 하고 아무것도 하지 않는다(읽기 전용, 간선 없는 Alt·Shift).
    Ignore,
    // 그 핀에서 연결 drag를 시작한다.
    Connect,
    // 그 핀의 간선을 모두 끊는다(Execute "Break Pin Links").
    BreakLinks,
    // 간선을 끊고 건너편 핀들에서 연결 drag한다(bracket "Move Pin Links").
    MoveLinks,
    // 간선을 두고 건너편 핀들에서 연결 drag한다(놓으면 Execute "Create Pin Link").
    CopyLinks
};

// 연결선 누름 종류다.
enum class GraphWirePress : uint8 {
    // NG5c 빈 곳 누름과 같다(marquee).
    Marquee,
    // 그 간선을 끊는다(Execute "Break Pin Link").
    BreakLink,
    // 커서에 가까운 끝을 떼고 다른 끝 핀에서 연결 drag한다(bracket "Move Pin Link").
    MoveLink
};

// 핀 누름 종류다: 읽기 전용은 Ignore, Alt는 간선이 있으면 BreakLinks(없으면 Ignore), Ctrl·Shift이고
// 간선이 있으면 Ctrl은 MoveLinks·Shift만이면 CopyLinks, 간선 없는 Shift는 Ignore(UE MarkedPin —
// NG6), 그 밖은 Connect다.
//
// 사용 예:
//   const GraphPinPress press = PinPressFor({.control = true}, true, false); // MoveLinks
GraphPinPress PinPressFor(const GraphPointerModifiers& modifiers, bool linked,
                          bool readOnly) noexcept;

// 연결선 누름 종류다: 읽기 전용은 Marquee, Alt는 BreakLink, 아니면 Ctrl은 MoveLink, 그 밖은
// Marquee다.
GraphWirePress WirePressFor(const GraphPointerModifiers& modifiers, bool readOnly) noexcept;

} // namespace rocks::editor
