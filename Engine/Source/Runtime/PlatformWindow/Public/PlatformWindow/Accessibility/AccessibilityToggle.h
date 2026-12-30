#pragma once

#include <Base/Types.h>

namespace rocks::platform {

// 켜고 끄는 노드의 상태다. None이면 켜고 끄는 노드가 아니다(Docs/Design/UiToolkit 53.14절).
enum class AccessibilityToggle : uint8 {
    None,
    Off,
    On,
    // 일부만 켜졌다(여러 대상을 함께 고친 체크 상자).
    Mixed
};

} // namespace rocks::platform
