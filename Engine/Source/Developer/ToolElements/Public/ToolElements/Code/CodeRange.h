#pragma once

#include <ToolElements/Code/CodePosition.h>

namespace rocks::ui {

// 문서 구간 [begin, end)다(Docs/Design/UiToolkit 53.13.3절). 줄 끝은 한 글자로 센다 — 앞 줄의
// 끝에서 다음 줄의 처음까지가 줄바꿈 하나다.
struct CodeRange {
    CodePosition begin{};
    CodePosition end{};

    constexpr bool operator==(const CodeRange&) const noexcept = default;

    constexpr bool IsEmpty() const noexcept {
        return begin == end;
    }
};

} // namespace rocks::ui
