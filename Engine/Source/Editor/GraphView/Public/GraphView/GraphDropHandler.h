#pragma once

#include <Core/Delegate.h>
#include <GraphView/GraphDropSpot.h>
#include <UiCore/DragOverReply.h>

namespace rocks::ui {

struct DragEvent;

} // namespace rocks::ui

namespace rocks::editor {

// 캔버스에 끌어 놓는 것을 받는 호스트의 처리기다(GraphCanvas::SetDropHandler — UE
// SGraphPanel::OnDragOver·OnDrop이 schema와 끌기 연산에 묻는 길). 세 delegate는 UI 스레드에서 끌기
// 사건 안에 불린다.
//
// 사용 예:
//   canvas->SetDropHandler(
//       {.over = Delegate<ui::DragOverReply(const GraphDropSpot&, const ui::DragEvent&)>::
//            CreateLambda([this](const GraphDropSpot& spot, const ui::DragEvent& event) noexcept {
//                return JudgeDrop(spot, event);
//            }),
//        .drop = Delegate<bool(const GraphDropSpot&, const ui::DragEvent&)>::CreateLambda(
//            [this](const GraphDropSpot& spot, const ui::DragEvent& event) noexcept {
//                return Drop(spot, event);
//            })});
struct GraphDropHandler {
    // 자리를 판정한다. 모르는 연산이면 Unhandled다(바깥 요소가 받는다).
    Delegate<ui::DragOverReply(const GraphDropSpot&, const ui::DragEvent&)> over{};
    // 놓은 것을 처리한다. 처리했으면 참이다. 캔버스의 그래프를 바꿔도 된다.
    Delegate<bool(const GraphDropSpot&, const ui::DragEvent&)> drop{};
    // 받을 수 없는 자리(노드 몸통)로 가거나 캔버스를 벗어났다. 끌기 연산의 판정 표시를 지운다.
    Delegate<void(const ui::DragEvent&)> leave{};
    // 노드 몸통 위도 받는다(GraphDropSpot::node). 거짓이면 노드 몸통은 묻지 않는다.
    bool takesNodes = false;
};

} // namespace rocks::editor
