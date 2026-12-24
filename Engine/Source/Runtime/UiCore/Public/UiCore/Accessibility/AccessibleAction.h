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
    ScrollIntoView,
    // 편집 칸의 글에서 구간을 고른다(AccessibleArgument::span). 읽기 전용이어도 된다.
    SelectText,
    // 편집 칸의 구간이 보이게 스크롤한다(AccessibleArgument::span).
    RevealText
};

} // namespace rocks::ui
