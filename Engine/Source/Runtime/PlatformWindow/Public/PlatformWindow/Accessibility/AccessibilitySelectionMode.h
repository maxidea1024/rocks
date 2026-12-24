#pragma once

#include <Base/Types.h>

namespace rocks::platform {

// 자손 항목을 고르는 노드(목록·탭 줄)의 선택 방식이다. None이면 고르는 노드가 아니다. 항목의 목록은
// 항목에서 위로 올라가며 처음 만나는, None이 아닌 노드다(Docs/Design/UiToolkit 53.14절).
enum class AccessibilitySelectionMode : uint8 {
    None,
    Single,
    Multiple
};

} // namespace rocks::platform
