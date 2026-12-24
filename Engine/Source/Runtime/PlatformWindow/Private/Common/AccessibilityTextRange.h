#pragma once

#include <Base/Types.h>

namespace rocks::platform {

// 글 안의 구간 [begin, end)다(Docs/Design/UiToolkit 53.14.6절). 위치는 UTF-16이다.
struct AccessibilityTextRange {
    uint32 begin = 0;
    uint32 end = 0;

    friend constexpr bool operator==(const AccessibilityTextRange&,
                                     const AccessibilityTextRange&) noexcept = default;
};

} // namespace rocks::platform
