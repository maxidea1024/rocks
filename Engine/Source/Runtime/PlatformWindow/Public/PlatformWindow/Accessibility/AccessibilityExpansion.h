#pragma once

#include <Base/Types.h>

namespace rocks::platform {

// 펼치고 접는 노드의 상태다. None이면 펼칠 것이 없는 노드다(Docs/Design/UiToolkit 53.14절).
enum class AccessibilityExpansion : uint8 {
    None,
    Collapsed,
    Expanded
};

} // namespace rocks::platform
