#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 드롭 대상 표시 상태다(Docs/Design/UiToolkit 36.2·36.10절 — UE SDropTarget의 인식·받음·거부).
// 값 순서가 우선순위다(여러 끌기 세션이 겹치면 큰 값이 보인다 — 활성 > 거부 > 후보).
enum class DropHintState : uint8 {
    // 끄는 세션이 없거나 받을 수 없다.
    None,
    // 끄는 연산을 받을 수 있는 후보다(포인터가 밖이어도 보인다).
    Candidate,
    // 포인터 아래에서 그 위치·조건으로 거부했다.
    Rejected,
    // 포인터 아래에서 받아들인다.
    Active
};

} // namespace rocks::ui
