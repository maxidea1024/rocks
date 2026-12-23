#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 판독기나 자동화 도구가 요소에 부탁할 수 있는 동작이다(Docs/Design/UiToolkit 53.14.3절). 사람이
// 조작한 것과 같은 알림을 낸다.
enum class AccessibleAction : uint8 {
    Focus,
    // 버튼·링크·메뉴 행을 누른다.
    Invoke,
    Toggle,
    // 이미 그 상태면 아무 일 없이 성공이다.
    Expand,
    Collapse,
    // 글자 전체를 바꾼다(AccessibleArgument::text).
    SetText,
    // 수를 바꾼다(AccessibleArgument::number).
    SetNumber,
    // 이 항목만 고른다.
    Select,
    AddToSelection,
    RemoveFromSelection,
    ScrollIntoView
};

} // namespace rocks::ui
