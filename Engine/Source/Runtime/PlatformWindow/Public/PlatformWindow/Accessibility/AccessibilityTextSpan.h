#pragma once

#include <Base/Types.h>

namespace rocks::platform {

// 도구가 가리킨 글의 구간이다(AccessibilityRequest::span). 위치는 도구가 읽은 글
// (AccessibilityText) 안의 UTF-16 위치다. 실행할 때는 글이 바뀌었을 수 있으므로 실행하는 쪽이 지금
// 글 안으로 맞춘다.
struct AccessibilityTextSpan {
    // 도구가 읽은 글의 첫 줄 번호다(AccessibilityText::firstLine).
    uint32 firstLine = 0;
    uint32 begin = 0;
    uint32 end = 0;

    friend constexpr bool operator==(const AccessibilityTextSpan&,
                                     const AccessibilityTextSpan&) noexcept = default;
};

} // namespace rocks::platform
