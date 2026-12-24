#pragma once

#include <Base/Types.h>

namespace rocks::platform {

// 노드가 내주는 값의 종류다(Docs/Design/UiToolkit 53.14.3절).
enum class AccessibilityValueKind : uint8 {
    None,
    // AccessibilityNode::text가 값이다(편집 칸).
    Text,
    // AccessibilityNode::number·minimum·maximum·step이 값이다(슬라이더·진행 막대).
    Number
};

} // namespace rocks::platform
