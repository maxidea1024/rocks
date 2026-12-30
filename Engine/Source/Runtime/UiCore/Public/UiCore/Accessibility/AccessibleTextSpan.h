#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 판독기가 가리킨 글의 구간이다(AccessibleArgument::span). 위치는 판독기가 읽은 글
// (AccessibleTextContent) 안의 UTF-16 위치다. 그 뒤에 글이 바뀌었을 수 있으므로 요소가 지금 글
// 안으로 맞춘다.
struct AccessibleTextSpan {
    // 판독기가 읽은 글의 첫 줄 번호다(AccessibleTextContent::firstLine).
    uint32 firstLine = 0;
    uint32 begin = 0;
    uint32 end = 0;

    friend constexpr bool operator==(const AccessibleTextSpan&,
                                     const AccessibleTextSpan&) noexcept = default;
};

} // namespace rocks::ui
