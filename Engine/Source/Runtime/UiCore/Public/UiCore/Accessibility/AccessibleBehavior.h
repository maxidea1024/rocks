#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 요소의 이름이나 요약을 어디서 얻는지다(Element::SetAccessibility).
enum class AccessibleBehavior : uint8 {
    // 요소가 스스로 주는 글자(DefaultAccessibleText)이고, 없으면 자식 글자를 잇는다.
    Auto,
    // SetAccessibility에 준 문구다.
    Custom,
    // 자식 글자를 잇는다.
    Summary,
    // 툴팁 설명 문구다.
    ToolTip,
    // 읽지 않는다. 이름에 정하면 요소가 접근성 트리에서 빠진다(자식은 남는다).
    Excluded
};

} // namespace rocks::ui
