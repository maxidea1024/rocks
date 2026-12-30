#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 문서가 바뀐 줄이다(Docs/Design/UiToolkit 53.13.3절): firstLine부터 removedLines줄이
// insertedLines줄로 바뀌었다. 한 편집이 여러 곳을 바꾸면 앞에서부터 차례로 오고, firstLine은 앞의
// 변경을 모두 적용한 뒤의 줄이다. 줄마다 값을 두는 쪽은 받은 순서대로 배열을 고치면 된다.
struct CodeChange {
    usize firstLine = 0;
    usize removedLines = 0;
    usize insertedLines = 0;

    constexpr bool operator==(const CodeChange&) const noexcept = default;
};

} // namespace rocks::ui
