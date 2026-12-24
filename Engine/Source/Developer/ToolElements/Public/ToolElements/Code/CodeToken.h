#pragma once

#include <Base/Types.h>
#include <ToolElements/Code/CodeTokenKind.h>

namespace rocks::ui {

// 한 줄의 구문 조각이다. 앞 조각의 end(첫 조각은 0)부터 end(byte) 앞까지다.
struct CodeToken {
    usize end = 0;
    CodeTokenKind kind = CodeTokenKind::Text;

    constexpr bool operator==(const CodeToken&) const noexcept = default;
};

} // namespace rocks::ui
