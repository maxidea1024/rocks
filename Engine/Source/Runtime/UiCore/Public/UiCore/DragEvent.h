#pragma once

#include <UiCore/DragOperation.h>
#include <UiCore/Element.h>

namespace rocks::ui {

// 끌기 사건이다(Docs/Design/UiToolkit 29.2절 — UE FDragDropEvent). 포인터 사건(창 좌표·사용자·
// 포인터), 그때의 수정키(key는 None — Ctrl로 복사 전환 같은 판단), 연산(강한 참조 — 콜백 안에서
// 끌기가 끝나도 사건이 가진 연산은 산다)이다.
struct DragEvent {
    PointerEvent pointer;
    KeyChord modifiers;
    SharedPtr<DragOperation> operation;
};

} // namespace rocks::ui
