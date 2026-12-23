#pragma once

#include <Base/Types.h>

namespace rocks::platform {

// 도구가 노드에 부탁할 수 있는 동작이다(Docs/Design/UiToolkit 53.14.3절). 노드가 받는 동작은
// AccessibilityActions에 담고, 부탁은 AccessibilityRequest로 온다.
enum class AccessibilityAction : uint8 {
    Focus,
    // 버튼·링크·메뉴 행을 누른다.
    Invoke,
    Toggle,
    Expand,
    Collapse,
    // 글자 전체를 바꾼다(AccessibilityRequest::text).
    SetText,
    // 수를 바꾼다(AccessibilityRequest::number).
    SetNumber,
    // 이 항목만 고른다.
    Select,
    AddToSelection,
    RemoveFromSelection,
    ScrollIntoView,
    // 편집 칸의 글에서 구간을 고른다(AccessibilityRequest::span). 읽기 전용이어도 된다.
    SelectText,
    // 편집 칸의 구간이 보이게 스크롤한다(AccessibilityRequest::span).
    RevealText
};

} // namespace rocks::platform
